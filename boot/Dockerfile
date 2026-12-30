FROM registry.access.redhat.com/ubi9/ubi-init:latest
RUN dnf -y install openssh-server iproute openssl shadow-utils systemd-udev && dnf clean all
COPY --chmod=0755 busybox /usr/local/bin/busybox
COPY --chmod=0755 udhcpc.sh /usr/local/sbin/uck-udhcpc
COPY dhcp.service /etc/systemd/system/uck-dhcp.service
COPY --chmod=0600 authorized_keys /root/.ssh/authorized_keys
RUN secret="$(od -An -N32 -tx1 /dev/urandom | tr -d ' \n')" && \
    hash="$(openssl passwd -6 "$secret")" && usermod -p "$hash" root && \
    chmod 0700 /root/.ssh && \
    printf '%s\n' 'PermitRootLogin prohibit-password' 'PasswordAuthentication no' 'KbdInteractiveAuthentication no' > /etc/ssh/sshd_config.d/10-cloudkey.conf && \
    printf '%s\n' 'RHEL 9 UBI Cloud Key experimental rootfs' > /usr/lib/version && \
    systemctl unmask getty.target systemd-udevd.service systemd-udev-trigger.service systemd-remount-fs.service && \
    systemctl enable sshd.service uck-dhcp.service serial-getty@ttyHSL0.service
