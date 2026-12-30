/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Explicit opt-in: provision hci0 with eth0's permanent address plus one. */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define BT_FAMILY 31
#define BT_HCI 1
#define HCI_DEV_NONE 0xffff
#define HCI_CHANNEL_CONTROL 3
#define EV_COMMAND_COMPLETE 1
#define EV_COMMAND_STATUS 2
#define OP_READ_INFO 0x04
#define OP_READ_CONFIG 0x37
#define OP_SET_PUBLIC 0x39
#define OPTION_PUBLIC_ADDRESS 0x02
struct hci_address { sa_family_t family; uint16_t device, channel; };
static unsigned get16(const uint8_t *p) { return p[0] | ((unsigned)p[1] << 8); }
static uint32_t get32(const uint8_t *p) { return get16(p) | ((uint32_t)get16(p+2) << 16); }
static int64_t now_ms(void) { struct timespec t; if (clock_gettime(CLOCK_MONOTONIC,&t)) return -1; return (int64_t)t.tv_sec*1000+t.tv_nsec/1000000; }

/* Network order; print no addresses. */
static int parse_address(const char *text, uint8_t mac[6])
{
    unsigned part[6]; int consumed=0;
    if (sscanf(text,"%2x:%2x:%2x:%2x:%2x:%2x%n",&part[0],&part[1],&part[2],
               &part[3],&part[4],&part[5],&consumed)!=6 || consumed!=17 ||
        (text[consumed]!='\n' && text[consumed]!='\0')) return -1;
    for (int i=0;i<6;i++) mac[i]=(uint8_t)part[i];
    return 0;
}

static int derive_address(const uint8_t mac[6], uint8_t result[6])
{
    if (mac[0] & 3) return -1;
    if (mac[3]==0xff && mac[4]==0xff && mac[5]==0xff) return -1;
    memcpy(result,mac,6);
    for (int i=5;i>=3;i--) if (++result[i]) break;
    return 0;
}

static int read_address(const char *path, uint8_t addr[6])
{
    FILE *f=fopen(path,"r"); char buf[64];
    if (!f) return -1;
    char *line=fgets(buf,sizeof(buf),f);
    fclose(f);
    return line ? parse_address(buf,addr) : -1;
}

static int local_collision(const uint8_t addr[6])
{
    DIR *d=opendir("/sys/class/net");
    if (!d) return -1;
    struct dirent *entry; int result=0;
    while ((entry=readdir(d))) {
        if (entry->d_name[0]=='.' || !strcmp(entry->d_name,"eth0")) continue;
        char path[512]; uint8_t other[6];
        if (snprintf(path,sizeof(path),"/sys/class/net/%s/address",entry->d_name)>=(int)sizeof(path)) { result=-1; break; }
        if (!read_address(path,other) && !memcmp(addr,other,6)) { result=1; break; }
    }
    closedir(d); return result;
}

/* Return MGMT status, or -1 on a transport/protocol error. */
static int command(int fd, unsigned opcode, const uint8_t *payload, size_t len,
                   uint8_t *reply, size_t *reply_len, int timeout_ms)
{
    uint8_t request[64]={ (uint8_t)opcode,(uint8_t)(opcode>>8),0,0,(uint8_t)len,0 };
    if (len>sizeof(request)-6) return -1;
    if (len) memcpy(request+6,payload,len);
    if (send(fd,request,len+6,0)!=(ssize_t)(len+6)) return -1;
    int64_t deadline=now_ms()+timeout_ms;
    while (now_ms()<deadline) {
        struct pollfd p={ .fd=fd,.events=POLLIN };
        int delay=(int)(deadline-now_ms());
        int rc=poll(&p,1,delay>0?delay:0);
        if (rc<0 && errno==EINTR) continue;
        if (rc<=0 || (p.revents & (POLLERR|POLLHUP|POLLNVAL))) break;
        uint8_t buf[4096]; ssize_t n=recv(fd,buf,sizeof(buf),0);
        if (n<0 && errno==EINTR) continue;
        if (n<6 || get16(buf+4)!=(size_t)n-6) return -1;
        if (get16(buf+2)!=0 || (get16(buf)!=EV_COMMAND_COMPLETE && get16(buf)!=EV_COMMAND_STATUS)) continue;
        if (n<9) return -1;
        if (get16(buf)==EV_COMMAND_STATUS) {
            if (get16(buf+7)!=opcode) continue;
            if (buf[6]) return buf[6];
            continue;
        }
        if (get16(buf+6)!=opcode) continue;
        if (buf[8]) return buf[8];
        size_t data_len=(size_t)n-9;
        if (data_len>*reply_len) return -1;
        memcpy(reply,buf+9,data_len); *reply_len=data_len;
        return 0;
    }
    return -1;
}

static int self_test(void)
{
    uint8_t input[6], out[6];
    if (parse_address("00:11:22:33:44:55\n",input) || derive_address(input,out) || out[5]!=0x56) return 1;
    if (parse_address("00:11:22:ff:ff:ff\n",input) || !derive_address(input,out)) return 1;
    if (parse_address("02:11:22:33:44:55\n",input) || !derive_address(input,out)) return 1;
    if (!parse_address("00:11:22:33:44:gg\n",input)) return 1;
    puts("Address derivation self-test passed"); return 0;
}

int main(int argc, char **argv)
{
    if (argc==2 && !strcmp(argv[1],"--self-test")) return self_test();
    if (argc>2 || (argc==2 && strcmp(argv[1],"--check"))) return 2;
    FILE *f=fopen("/sys/class/net/eth0/addr_assign_type","r"); int type=-1;
    if (!f || fscanf(f,"%d",&type)!=1 || type!=0) { if(f) fclose(f); fputs("eth0 does not report a permanent address\n",stderr); return 1; }
    fclose(f);
    uint8_t mac[6], derived[6], little[6];
    if (read_address("/sys/class/net/eth0/address",mac) || derive_address(mac,derived)) {
        fputs("Could not derive a valid address from eth0\n",stderr); return 1;
    }
    if (local_collision(derived)!=0) { fputs("Address conflicts locally or interfaces could not be checked\n",stderr); return 1; }
    for (int i=0;i<6;i++) little[i]=derived[5-i];
    if (argc==2) { puts("Ethernet-derived address passed local validation; global uniqueness is unverified."); return 0; }
    struct hci_address addr={BT_FAMILY,HCI_DEV_NONE,HCI_CHANNEL_CONTROL};
    int fd=socket(BT_FAMILY,SOCK_RAW|SOCK_CLOEXEC,BT_HCI);
    if (fd<0 || bind(fd,(struct sockaddr *)&addr,sizeof(addr))) { perror("MGMT socket"); if(fd>=0)close(fd); return 1; }
    uint8_t reply[512]; size_t n=sizeof(reply);
    int status=command(fd,OP_READ_CONFIG,NULL,0,reply,&n,5000);
    if (status || n<10 || !(get32(reply+2)&OPTION_PUBLIC_ADDRESS) || !(get32(reply+6)&OPTION_PUBLIC_ADDRESS)) {
        fputs("Controller is not awaiting a programmable public address\n",stderr); close(fd); return 1;
    }
    n=sizeof(reply); status=command(fd,OP_SET_PUBLIC,little,6,reply,&n,5000);
    if (status) { fprintf(stderr,"Public-address request failed (status %d)\n",status); close(fd); return 1; }
    for (int i=0;i<45;i++) {
        n=sizeof(reply); status=command(fd,OP_READ_INFO,NULL,0,reply,&n,2000);
        if (!status && n>=17) {
            if (memcmp(reply,little,6)) { fputs("Controller address does not match request\n",stderr); close(fd); return 1; }
            puts("Controller configured with Ethernet-derived address; identity verified privately.");
            close(fd); return 0;
        }
        sleep(1);
    }
    fputs("Controller did not finish address configuration\n",stderr); close(fd); return 1;
}
