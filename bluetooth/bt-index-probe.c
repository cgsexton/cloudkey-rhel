/* Read-only Linux Bluetooth management controller enumeration; no BlueZ needed. */
#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define BT_FAMILY 31
#define BT_PROTO_HCI 1
#define HCI_DEV_NONE 0xffff
#define HCI_CHANNEL_CONTROL 3
#define MGMT_READ_INDEX_LIST 3
#define MGMT_READ_UNCONF_INDEX_LIST 0x36
#define MGMT_CMD_COMPLETE 1
#define MGMT_CMD_STATUS 2

struct hci_address {
    sa_family_t family;
    unsigned short dev;
    unsigned short channel;
};

static unsigned int u16le(const unsigned char *p)
{
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8);
}

/* Return 1 when processed, 0 for another event, -1 for a malformed result. */
static int parse(const unsigned char *p, size_t size, unsigned int expected_opcode)
{
    unsigned int event, length, opcode, count, i;

    if (size < 6 || (length = u16le(p + 4)) != size - 6)
        return -1;
    event = u16le(p);
    if (event != MGMT_CMD_COMPLETE && event != MGMT_CMD_STATUS)
        return 0;
    if (length < 3)
        return -1;
    opcode = u16le(p + 6);
    if (opcode != expected_opcode)
        return 0;
    if (p[8] != 0 || event != MGMT_CMD_COMPLETE) {
        fprintf(stderr, "Bluetooth management command failed: status 0x%02x\n", p[8]);
        return -1;
    }
    if (length < 5)
        return -1;
    count = u16le(p + 9);
    if (length != 5 + count * 2)
        return -1;
    printf("Controllers: %u\n", count);
    for (i = 0; i < count; i++)
        printf("hci%u\n", u16le(p + 11 + i * 2));
    return 1;
}

int main(int argc, char **argv)
{
    unsigned char command[] = {3, 0, 0xff, 0xff, 0, 0};
    const unsigned char good[] = {1, 0, 0xff, 0xff, 7, 0, 3, 0, 0, 1, 0, 2, 0};
    struct hci_address addr = {BT_FAMILY, HCI_DEV_NONE, HCI_CHANNEL_CONTROL};
    struct pollfd pollfd;
    unsigned char packet[4096];
    ssize_t size;
    int fd, ret;

    if (argc == 2 && strcmp(argv[1], "--self-test") == 0) {
        if (parse(good, sizeof(good), MGMT_READ_INDEX_LIST) != 1 ||
            parse(good, sizeof(good) - 1, MGMT_READ_INDEX_LIST) != -1 ||
            parse(good, sizeof(good), MGMT_READ_UNCONF_INDEX_LIST) != 0)
            return 1;
        puts("Parser self-test passed");
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--unconfigured") == 0)
        command[0] = MGMT_READ_UNCONF_INDEX_LIST;
    else if (argc != 1) {
        fprintf(stderr, "Usage: %s [--self-test|--unconfigured]\n", argv[0]);
        return 2;
    }
    fd = socket(BT_FAMILY, SOCK_RAW | SOCK_CLOEXEC, BT_PROTO_HCI);
    if (fd < 0) {
        perror("Bluetooth management socket");
        return 1;
    }
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 ||
        send(fd, command, sizeof(command), 0) != (ssize_t)sizeof(command)) {
        perror("Bluetooth management request");
        close(fd);
        return 1;
    }
    pollfd.fd = fd;
    pollfd.events = POLLIN;
    for (;;) {
        ret = poll(&pollfd, 1, 3000);
        if (ret <= 0) {
            if (ret == 0)
                fprintf(stderr, "Bluetooth management request timed out\n");
            else
                perror("poll");
            close(fd);
            return 1;
        }
        size = recv(fd, packet, sizeof(packet), 0);
        if (size < 0) {
            perror("recv");
            close(fd);
            return 1;
        }
        ret = parse(packet, (size_t)size, command[0]);
        if (ret != 0) {
            close(fd);
            return ret == 1 ? 0 : 1;
        }
    }
}
