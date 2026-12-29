#include "device.h"
#include <errno.h>
#include <fcntl.h>
#include <spawn.h>
#include <string.h>
#include <sys/disk.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#ifdef TESTDISKS // disk images belong to the user: no password window
int device_open(const char* path) { return open(path, O_RDWR); }
#else
int device_open(const char* path) {
    int pair[2], fd = -1, status;
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, pair)) return -1;
    fcntl(pair[0], F_SETFD, FD_CLOEXEC);
    char* args[] = {"/usr/libexec/authopen", "-stdoutpipe", "-o", "2", (char*)path, NULL}; // 2 = O_RDWR
    char* env[] = {NULL};
    posix_spawn_file_actions_t io;
    posix_spawn_file_actions_init(&io);
    posix_spawn_file_actions_adddup2(&io, pair[1], 1);
    pid_t pid;
    int e = posix_spawn(&pid, args[0], &io, NULL, args, env);
    posix_spawn_file_actions_destroy(&io);
    close(pair[1]);
    if (!e) {
        char byte[16];
        union { struct cmsghdr h; char room[CMSG_SPACE(sizeof(int))]; } c;
        struct iovec v = {byte, sizeof(byte)};
        struct msghdr m = {.msg_iov = &v, .msg_iovlen = 1, .msg_control = &c, .msg_controllen = sizeof(c)};
        ssize_t n;
        do n = recvmsg(pair[0], &m, 0); while (n < 0 && errno == EINTR);
        struct cmsghdr* h = n > 0 ? CMSG_FIRSTHDR(&m) : NULL;
        if (h && h->cmsg_level == SOL_SOCKET && h->cmsg_type == SCM_RIGHTS) memcpy(&fd, CMSG_DATA(h), sizeof(fd));
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    }
    close(pair[0]);
    return fd;
}
#endif
uint64_t device_size(int fd) {
    uint64_t blocks = 0;
    uint32_t size = 0;
    if (ioctl(fd, DKIOCGETBLOCKCOUNT, &blocks) || ioctl(fd, DKIOCGETBLOCKSIZE, &size)) return 0;
    return blocks * size;
}
int device_write(void* fd, uint64_t at, const void* data, uint32_t n) {
    for (uint32_t i = 0; i < n;) {
        ssize_t k = pwrite((int)(intptr_t)fd, (const char*)data + i, n - i, (off_t)(at + i));
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return 0;
        i += (uint32_t)k;
    }
    return 1;
}
int device_read(void* fd, uint64_t at, void* data, uint32_t n) {
    for (uint32_t i = 0; i < n;) {
        ssize_t k = pread((int)(intptr_t)fd, (char*)data + i, n - i, (off_t)(at + i));
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return 0;
        i += (uint32_t)k;
    }
    return 1;
}
int device_flush(void* fd) { return !ioctl((int)(intptr_t)fd, DKIOCSYNCHRONIZECACHE) || errno == ENOTSUP || errno == ENOTTY; }
