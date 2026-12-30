#include "fonts.h"
#include <algorithm>
#include <array>
#include <arpa/inet.h>
#include <cerrno>
#include <chrono>
#include <cctype>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <fstream>
#include <ifaddrs.h>
#include <iomanip>
#include <iostream>
#include <linux/fb.h>
#include <linux/kd.h>
#include <net/if.h>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <sys/ioctl.h>
#include <sys/statvfs.h>
#include <sys/sysinfo.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {
constexpr int W = 160, H = 60, PAGES = 8, BYTES = W * PAGES;
volatile std::sig_atomic_t stopping = 0;
void signal_handler(int) { stopping = 1; }

struct Box { int x, y, w, h; };
struct Canvas {
    std::array<std::uint8_t, W * H> pixels{};
    void set(int x, int y, std::uint8_t value = 255) {
        if (x < 0 || x >= W || y < 0 || y >= H) return;
        pixels[y * W + x] = value;
    }
    std::uint8_t get(int x, int y) const {
        return x >= 0 && x < W && y >= 0 && y < H ? pixels[y * W + x] : 0;
    }
    void line(int x1, int y1, int x2, int y2, std::uint8_t value = 255) {
        if (y1 == y2) for (int x = x1; x <= x2; ++x) set(x, y1, value);
        if (x1 == x2) for (int y = y1; y <= y2; ++y) set(x1, y, value);
    }
    Canvas shifted(int dx, int dy) const {
        Canvas out;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x)
                if (get(x, y)) out.set(x + dx, y + dy, get(x, y));
        return out;
    }
    std::array<std::uint8_t, BYTES> packed_mono() const {
        std::array<std::uint8_t, BYTES> bytes{};
        for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x)
            if (get(x, y)) bytes[(y / 8) * W + x] |= static_cast<std::uint8_t>(1u << (y % 8));
        return bytes;
    }
};

enum class Font { Small, Large };
void text(Canvas &c, const Box &b, const std::string &str, Font font, std::uint8_t value = 255) {
    int x = b.x;
    const int gw = font == Font::Small ? 5 : 6, gh = font == Font::Small ? 8 : 12;
    for (unsigned char ch : str) {
        if (x >= b.x + b.w) break;
        if (ch < 32 || ch > 126) ch = '?';
        const auto *rows = font == Font::Small ? spleen5x8[ch - 32] : spleen6x12[ch - 32];
        for (int yy = 0; yy < gh && yy < b.h; ++yy)
            for (int xx = 0; xx < gw && x + xx < b.x + b.w; ++xx)
                if (rows[yy] & (0x80u >> xx)) c.set(x + xx, b.y + yy, value);
        x += gw;
    }
}
void bar(Canvas &c, int x, int y, int w, int h, const std::optional<int> &value) {
    c.line(x, y, x + w - 1, y, 112); c.line(x, y + h - 1, x + w - 1, y + h - 1, 112);
    c.line(x, y, x, y + h - 1, 112); c.line(x + w - 1, y, x + w - 1, y + h - 1, 112);
    if (value) {
        int fill = (w - 2) * std::clamp(*value, 0, 100) / 100;
        for (int yy = y + 1; yy < y + h - 1; ++yy)
            for (int xx = x + 1; xx < x + 1 + fill; ++xx) c.set(xx, yy, 208);
    }
}
std::string percentage(const std::optional<int> &v) {
    char s[8];
    if (!v) return " --%";
    std::snprintf(s, sizeof(s), "%3d%%", std::clamp(*v, 0, 100));
    return s;
}
struct Metrics {
    std::string clock = "--:--:--", ip = "-";
    std::string rx = "-", tx = "-", uptime = "-";
    std::string memory_amount = "-", disk_amount = "-";
    std::optional<int> cpu, memory, disk, temp_c, temp_max_c, gpu_temp_c, gpu_temp_max_c;
};
void clock_text(Canvas &c, const std::string &clock) {
    int x = 2;
    for (unsigned char ch : clock) {
        if (x + 8 > 80) break;
        if (ch < 32 || ch > 126) ch = '?';
        const auto *rows = spleen8x16[ch - 32];
        for (int y = 0; y < 16; ++y)
            for (int px = 0; px < 8; ++px)
                if (rows[y] & (0x80u >> px)) c.set(x + px, 2 + y);
        x += 8;
    }
}
void thermometer(Canvas &c, int left, const char *label,
                 const std::optional<int> &temp, const std::optional<int> &limit) {
    text(c, {left - 4,13,15,8}, label, Font::Small);
    c.line(left + 2, 23, left + 5, 23, 160); c.line(left + 1, 24, left + 1, 39, 160);
    c.line(left + 6, 24, left + 6, 39, 160); c.line(left, 40, left, 43, 160);
    c.line(left + 7, 40, left + 7, 43, 160); c.line(left + 1, 44, left + 6, 44, 160);
    if (temp && limit && *limit > 0) {
        const int fill = std::clamp(*temp, 0, *limit) * 15 / *limit;
        for (int y = 39 - fill; y <= 42; ++y)
            for (int x = left + (y >= 40 ? 2 : 3); x <= left + (y >= 40 ? 5 : 4); ++x) c.set(x, y, 224);
    }
    text(c, {left - 5,49,20,8}, temp ? std::to_string(*temp) + "C" : "--C", Font::Small);
}
Canvas render(const Metrics &m, int screen = 0) {
    Canvas c;
    if (screen == 1) {
        text(c, {2,1,113,12}, "IP:" + m.ip, Font::Large);
        text(c, {2,15,113,12}, "UP:" + m.uptime, Font::Large, 192);
        text(c, {2,29,113,12}, "RX:" + m.rx, Font::Large, 224);
        text(c, {2,43,113,12}, "TX:" + m.tx, Font::Large, 224);
        thermometer(c, 121, "CPU", m.temp_c, m.temp_max_c);
        thermometer(c, 144, "GPU", m.gpu_temp_c, m.gpu_temp_max_c);
        return c;
    }
    clock_text(c, m.clock);
    const std::array<std::optional<int>,3> v{m.cpu, m.memory, m.disk};
    const std::array<const char *,3> labels{"CPU", "MEM", "DSK"};
    for (int i = 0; i < 3; ++i) {
        int y = 21 + 12 * i;
        text(c, {2,y,18,12}, labels[i], Font::Large, 192);
        if (i > 0) text(c, {25,y + 2,50,8}, i == 1 ? m.memory_amount : m.disk_amount, Font::Small, 192);
        bar(c, 79, y + 3, 48, 6, v[i]);
        text(c, {132,y,24,12}, percentage(v[i]), Font::Large);
    }
    return c;
}

// Each display fades for two seconds, remains fully visible for ten seconds,
// then the second fades out for two seconds, followed by five seconds of darkness.
struct CycleFrame { int screen; int brightness; };
CycleFrame cycle_frame(std::chrono::milliseconds elapsed) {
    const auto phase = elapsed.count() % 31000;
    if (phase >= 26000) return {-1, 0};
    if (phase >= 24000) return {1, static_cast<int>(255 - ((phase - 24000) / 250) * 32)};
    const int screen = phase >= 12000 ? 1 : 0;
    const auto within = phase % 12000;
    return {screen, static_cast<int>(within < 2000 ? (within / 250) * 32 : 255)};
}
Canvas dimmed(Canvas canvas, int brightness) {
    for (auto &pixel : canvas.pixels)
        pixel = static_cast<std::uint8_t>(static_cast<int>(pixel) * brightness / 255);
    return canvas;
}

struct Cpu { std::uint64_t total = 0, idle = 0; };
std::optional<Cpu> read_cpu() {
    std::ifstream f("/proc/stat"); std::string line, label;
    if (!std::getline(f, line)) return {};
    std::istringstream in(line); std::array<std::uint64_t,8> v{};
    in >> label;
    for (auto &n : v) if (!(in >> n)) return {};
    Cpu c; for (auto n : v) c.total += n;
    c.idle = v[3] + v[4]; return c;
}
std::optional<int> cpu_pct(const std::optional<Cpu> &a, const std::optional<Cpu> &b) {
    if (!a || !b || b->total <= a->total || b->idle < a->idle) return {};
    auto total = b->total - a->total;
    auto idle = std::min(total, b->idle - a->idle);
    return static_cast<int>((100 * (total - idle) + total / 2) / total);
}
struct Usage { std::optional<int> pct; std::string amount = "-"; };
std::string amounts(double used, double total) {
    const char *unit = "G";
    used /= 1073741824.0; total /= 1073741824.0;
    if (total >= 1000) { used /= 1024; total /= 1024; unit = "T"; }
    char out[32];
    if (total < 100) std::snprintf(out, sizeof(out), "%.1f/%.1f%s", used, total, unit);
    else std::snprintf(out, sizeof(out), "%.0f/%.0f%s", used, total, unit);
    return out;
}
Usage memory_usage() {
    std::ifstream f("/proc/meminfo"); std::string line;
    std::uint64_t total = 0, avail = 0; bool found = false;
    while (std::getline(f, line)) {
        std::istringstream in(line); std::string key; std::uint64_t value;
        if (!(in >> key >> value)) continue;
        if (key == "MemTotal:") total = value;
        if (key == "MemAvailable:") { avail = value; found = true; }
    }
    if (!total || !found) return {};
    avail = std::min(avail, total);
    return {static_cast<int>((100 * (total - avail) + total / 2) / total),
            amounts(static_cast<double>(total - avail) * 1024, static_cast<double>(total) * 1024)};
}
Usage disk_usage() {
    struct statvfs s{};
    if (statvfs("/", &s) || !s.f_blocks) return {};
    auto used = s.f_blocks - std::min(s.f_blocks, s.f_bfree);
    return {static_cast<int>(100.0 * static_cast<double>(used) / static_cast<double>(s.f_blocks) + 0.5),
            amounts(static_cast<double>(used) * s.f_frsize, static_cast<double>(s.f_blocks) * s.f_frsize)};
}
std::optional<std::uint64_t> number_file(const std::string &path) {
    std::ifstream f(path); std::string value;
    if (!(f >> value) || value.empty() ||
        !std::all_of(value.begin(), value.end(), [](unsigned char c) { return std::isdigit(c); })) return {};
    try { return std::stoull(value); } catch (const std::exception &) { return {}; }
}
std::string default_iface() {
    std::ifstream f("/proc/net/route"); std::string line; std::getline(f, line);
    while (std::getline(f, line)) {
        std::istringstream in(line); std::string name, dest, gateway, flags;
        if (!(in >> name >> dest >> gateway >> flags) || dest != "00000000") continue;
        try { if (std::stoul(flags, nullptr, 16) & 1u) return name; } catch (const std::exception &) {}
    }
    return {};
}
struct Network { std::string name, ip; std::optional<std::uint64_t> rx, tx; };
Network read_network() {
    ifaddrs *head = nullptr;
    if (getifaddrs(&head)) return {};
    const auto preferred = default_iface();
    Network first, first_any, selected;
    for (auto *p = head; p; p = p->ifa_next) {
        if (!p->ifa_name || (p->ifa_flags & IFF_LOOPBACK)) continue;
        Network n; n.name = p->ifa_name;
        if (first_any.name.empty()) first_any = n;
        if (!(p->ifa_flags & IFF_UP)) continue;
        if (first.name.empty()) first = n;
        if (n.name == preferred) { selected = n; break; }
    }
    if (selected.name.empty()) selected = first;
    if (selected.name.empty()) selected = first_any;
    for (auto *p = head; p; p = p->ifa_next) {
        if (!p->ifa_name || selected.name != p->ifa_name || !p->ifa_addr || p->ifa_addr->sa_family != AF_INET) continue;
        char buf[INET_ADDRSTRLEN]{};
        auto *sin = reinterpret_cast<sockaddr_in *>(p->ifa_addr);
        if (inet_ntop(AF_INET, &sin->sin_addr, buf, sizeof(buf))) { selected.ip = buf; break; }
    }
    freeifaddrs(head);
    if (!selected.name.empty()) {
        auto base = "/sys/class/net/" + selected.name + "/statistics/";
        selected.rx = number_file(base + "rx_bytes"); selected.tx = number_file(base + "tx_bytes");
    }
    return selected;
}
std::string rate(const std::optional<std::uint64_t> &prev, const std::optional<std::uint64_t> &now, double seconds) {
    if (!prev || !now || *now < *prev || seconds <= 0) return "-";
    double n = static_cast<double>(*now - *prev) * 8.0 / seconds;
    const char *units[] = {"", "K", "M", "G", "T"}; int u = 0;
    while (n >= 1000 && u < 4) { n /= 1000; ++u; }
    char out[16];
    if (u && n < 100) std::snprintf(out, sizeof(out), "%.1f%s", n, units[u]);
    else std::snprintf(out, sizeof(out), "%.0f%s", n, units[u]);
    return std::string(out) + "b/s";
}
void read_temperatures(Metrics &m) {
    for (int zone = 0; zone < 128; ++zone) {
        const auto base = "/sys/class/thermal/thermal_zone" + std::to_string(zone) + "/";
        std::ifstream type(base + "type"), temp_file(base + "temp");
        std::string kind; long raw;
        if (!(type >> kind) || !(temp_file >> raw) || raw < -100000 || raw > 200000) continue;
        const bool is_cpu = kind.rfind("cpu", 0) == 0 && kind.find("-thermal") != std::string::npos;
        const bool is_gpu = kind == "gpu-thermal";
        if (!is_cpu && !is_gpu) continue;
        const int temp = static_cast<int>(raw >= 0 ? (raw + 500) / 1000 : (raw - 500) / 1000);
        auto &value = is_cpu ? m.temp_c : m.gpu_temp_c;
        auto &maximum = is_cpu ? m.temp_max_c : m.gpu_temp_max_c;
        if (value && temp <= *value) continue;
        value = temp;
        maximum.reset();
        for (int i = 0; i < 16; ++i) {
            auto trip = base + "trip_point_" + std::to_string(i);
            std::ifstream trip_type(trip + "_type"), trip_limit(trip + "_temp");
            std::string trip_kind; long limit;
            if ((trip_type >> trip_kind) && trip_kind == "critical" &&
                (trip_limit >> limit) && limit > 0 && limit < 1000000) {
                maximum = static_cast<int>(limit / 1000); break;
            }
        }
    }
}
struct Sampler {
    std::optional<Cpu> previous_cpu;
    Network previous_network;
    std::chrono::steady_clock::time_point previous_time{};
    Metrics read() {
        Metrics m;
        struct timespec ts{}; std::tm local{}; char b[64]{};
        if (!clock_gettime(CLOCK_REALTIME, &ts) && localtime_r(&ts.tv_sec, &local)) {
            std::strftime(b, sizeof(b), "%H:%M:%S", &local); m.clock = b;
        }
        auto cpu = read_cpu(); m.cpu = cpu_pct(previous_cpu, cpu); previous_cpu = cpu;
        auto mem = memory_usage(), disk = disk_usage();
        m.memory = mem.pct; m.memory_amount = mem.amount; m.disk = disk.pct; m.disk_amount = disk.amount;
        struct sysinfo info{};
        if (!sysinfo(&info)) {
            const auto up = std::max(0L, info.uptime);
            m.uptime = std::to_string(up / 86400) + "d" + std::to_string((up / 3600) % 24) + "h";
        }
        read_temperatures(m);
        auto network = read_network(); auto now = std::chrono::steady_clock::now();
        if (!network.name.empty()) {
            if (!network.ip.empty()) m.ip = network.ip;
            if (network.name == previous_network.name && previous_time.time_since_epoch().count()) {
                double seconds = std::chrono::duration<double>(now - previous_time).count();
                m.rx = rate(previous_network.rx, network.rx, seconds); m.tx = rate(previous_network.tx, network.tx, seconds);
            }
        }
        previous_network = network; previous_time = now; return m;
    }
};

struct Console {
    int fd = -1, previous = KD_TEXT;
    Console() {
        fd = open("/dev/tty1", O_RDWR | O_NOCTTY | O_CLOEXEC);
        if (fd < 0 || ioctl(fd, KDGETMODE, &previous) < 0 || ioctl(fd, KDSETMODE, KD_GRAPHICS) < 0) {
            if (fd >= 0) close(fd);
            fd = -1;
            throw std::runtime_error("cannot claim /dev/tty1");
        }
    }
    ~Console() { if (fd >= 0) { ioctl(fd, KDSETMODE, previous); close(fd); } }
};
struct Output {
    int fd = -1; bool framebuffer = false;
    fb_var_screeninfo var{}; fb_fix_screeninfo fix{};
    explicit Output(const std::string &path) {
        int flags = O_WRONLY | O_CLOEXEC;
        if (path.rfind("/dev/", 0) != 0) flags |= O_CREAT | O_TRUNC;
        fd = open(path.c_str(), flags, 0600);
        if (fd < 0) throw std::runtime_error("cannot open output " + path + ": " + std::strerror(errno));
        framebuffer = ioctl(fd, FBIOGET_VSCREENINFO, &var) == 0;
        if (!framebuffer && path == "/dev/fb0") throw std::runtime_error("cannot query /dev/fb0");
        if (framebuffer) {
            if (ioctl(fd, FBIOGET_FSCREENINFO, &fix) < 0 || var.xres != W || var.yres != H ||
                var.xoffset || var.yoffset || (var.bits_per_pixel != 16 && var.bits_per_pixel != 32) ||
                fix.type != FB_TYPE_PACKED_PIXELS || fix.line_length < W * (var.bits_per_pixel / 8) ||
                fix.line_length > 65536 || static_cast<std::uint64_t>(fix.smem_len) < static_cast<std::uint64_t>(fix.line_length) * H)
                throw std::runtime_error("unsupported framebuffer mode");
            for (auto field : {var.red, var.green, var.blue})
                if (!field.length || field.length > 8 || field.msb_right || field.offset + field.length > var.bits_per_pixel)
                    throw std::runtime_error("unsupported framebuffer pixel format");
        }
    }
    ~Output() { if (fd >= 0) close(fd); }
    void write_all(const std::uint8_t *data, std::size_t size) {
        if (lseek(fd, 0, SEEK_SET) < 0 && errno != ESPIPE && (framebuffer || errno != EINVAL))
            throw std::runtime_error("cannot seek output");
        std::size_t done = 0;
        while (done < size) {
            auto n = ::write(fd, data + done, size - done);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) throw std::runtime_error("display write failed");
            done += static_cast<std::size_t>(n);
        }
    }
    void draw(const Canvas &c) {
        if (!framebuffer) {
            auto packed = c.packed_mono();
            write_all(packed.data(), packed.size());
            return;
        }
        const auto bpp = var.bits_per_pixel / 8;
        std::vector<std::uint8_t> pixels(static_cast<std::size_t>(fix.line_length) * H, 0);
        for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
            std::uint32_t p = 0;
            auto gray = c.get(x, y);
            for (auto field : {var.red, var.green, var.blue})
                p |= ((static_cast<std::uint32_t>(gray) * ((1u << field.length) - 1)) / 255) << field.offset;
            auto off = static_cast<std::size_t>(y) * fix.line_length + x * bpp;
            for (unsigned i = 0; i < bpp; ++i) pixels[off + i] = (p >> (8 * i)) & 255;
        }
        write_all(pixels.data(), pixels.size());
    }
};
Metrics example() {
    Metrics m; m.clock = "18:48:05"; m.ip = "192.0.2.42";
    m.uptime = "14d6h"; m.temp_c = 54; m.temp_max_c = 100; m.gpu_temp_c = 48; m.gpu_temp_max_c = 90;
    m.cpu = 64; m.memory = 75; m.disk = 38;
    m.memory_amount = "2.1/2.8G"; m.disk_amount = "2.2/5.9G";
    m.rx = "12.4Mb/s"; m.tx = "1.8Mb/s"; return m;
}
void ascii(const Canvas &c, std::ostream &out) {
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            auto gray = c.get(x, y);
            out << (gray == 0 ? ' ' : (gray < 128 ? '.' : (gray < 224 ? '+' : '#')));
        }
        out << '\n';
    }
}
void pgm(const Canvas &c, const std::string &path) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << "P5\n" << W << ' ' << H << "\n255\n";
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) out.put(static_cast<char>(c.get(x, y)));
    if (!out) throw std::runtime_error("cannot write PGM preview");
}
void self_test() {
    Canvas c; c.set(0,0); c.set(0,7); c.set(0,8); c.set(159,59); c.set(0,60);
    auto packed = c.packed_mono();
    if (packed[0] != 0x81 || packed[160] != 1 || packed[1279] != 8 || (packed[1120] & 0xf0))
        throw std::runtime_error("vertical-page packing test failed");
    auto shifted = c.shifted(1,1);
    if (!shifted.get(1,1) || shifted.get(0,0))
        throw std::runtime_error("shift test failed");
    if (cpu_pct(Cpu{100,50}, Cpu{200,100}) != 50 || cpu_pct(Cpu{100,50}, Cpu{100,50}))
        throw std::runtime_error("CPU delta test failed");
    if (rate(0, 125000, 1.0) != "1.0Mb/s")
        throw std::runtime_error("network rate conversion test failed");
    if (cycle_frame(std::chrono::milliseconds(0)).screen != 0 ||
        cycle_frame(std::chrono::milliseconds(1000)).brightness != 128 ||
        cycle_frame(std::chrono::milliseconds(2000)).brightness != 255 ||
        cycle_frame(std::chrono::milliseconds(12000)).screen != 1 ||
        cycle_frame(std::chrono::milliseconds(24000)).brightness != 255 ||
        cycle_frame(std::chrono::milliseconds(25000)).brightness != 127 ||
        cycle_frame(std::chrono::milliseconds(26000)).screen != -1 ||
        cycle_frame(std::chrono::milliseconds(31000)).screen != 0 ||
        dimmed(c, 0).get(0, 0) != 0)
        throw std::runtime_error("screen cycle test failed");
    if (std::string("255.255.255.255").size() * 5 > 78)
        throw std::runtime_error("full IPv4 address does not fit");
    auto frame = render(example());
    auto page = frame.packed_mono();
    for (int x = 0; x < W; ++x) if (page[7 * W + x] & 0xf0)
        throw std::runtime_error("page 7 high bits must be zero");
    std::cout << "Self-test passed\n";
}
}

int main(int argc, char **argv) {
    try {
        bool dry = false, mock = false, once = false, test = false;
        int preview_screen = 0;
        std::string output, preview;
        for (int i = 1; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "--dry-run") dry = true;
            else if (a == "--mock") mock = true;
            else if (a == "--once") once = true;
            else if (a == "--self-test") test = true;
            else if (a == "--screen" && i + 1 < argc) {
                std::string choice = argv[++i];
                if (choice != "1" && choice != "2") throw std::runtime_error("--screen must be 1 or 2");
                preview_screen = choice == "1" ? 0 : 1;
            }
            else if ((a == "--output" || a == "--preview-pgm") && i + 1 < argc) {
                if (a == "--output") output = argv[++i]; else preview = argv[++i];
            } else throw std::runtime_error("usage: cloudkey-oled [--output PATH] [--dry-run] [--once] [--mock] [--screen 1|2] [--preview-pgm PATH] [--self-test]");
        }
        if (test) { self_test(); return 0; }
        if (mock && !dry) throw std::runtime_error("--mock requires --dry-run");
        if (!preview.empty() && !dry) throw std::runtime_error("--preview-pgm requires --dry-run");
        if (dry) {
            Sampler sampler; Metrics m;
            if (mock) m = example();
            else { sampler.read(); std::this_thread::sleep_for(std::chrono::seconds(1)); m = sampler.read(); }
            auto c = render(m, preview_screen);
            if (!preview.empty()) pgm(c, preview);
            if (output.empty()) ascii(c, std::cout);
            else { std::ofstream out(output); ascii(c, out); if (!out) throw std::runtime_error("cannot write ASCII preview"); }
            return 0;
        }
        std::signal(SIGTERM, signal_handler); std::signal(SIGINT, signal_handler);
        Output sink(output.empty() ? "/dev/fb0" : output);
        std::optional<Console> console;
        if (sink.framebuffer) console.emplace();
        Sampler sampler; Metrics metrics = sampler.read();
        auto started = std::chrono::steady_clock::now(); Canvas previous; bool first = true;
        auto next_sample = started + std::chrono::seconds(1);
        constexpr std::array<std::array<int,2>,5> shifts{{{{0,0}},{{1,1}},{{-1,-1}},{{1,-1}},{{-1,1}}}};
        while (!stopping) {
            auto now = std::chrono::steady_clock::now();
            if (now >= next_sample) { metrics = sampler.read(); next_sample = now + std::chrono::seconds(1); }
            auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - started);
            auto seconds = std::chrono::duration_cast<std::chrono::seconds>(elapsed).count();
            auto shift = shifts[static_cast<std::size_t>((seconds / 60) % shifts.size())];
            auto phase = once ? CycleFrame{0, 255} : cycle_frame(elapsed);
            Canvas frame;
            if (phase.screen >= 0) frame = dimmed(render(metrics, phase.screen), phase.brightness).shifted(shift[0], shift[1]);
            if (first || frame.pixels != previous.pixels) { sink.draw(frame); previous = frame; first = false; }
            if (once) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "cloudkey-oled: " << e.what() << '\n'; return 1;
    }
}
