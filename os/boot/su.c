// Root for the PC's adb shell in our own OS. The maker's adbd always gives up root,
// with no way back, so init runs this as a service with full rights:
//   su --serve          the service; init makes its socket, open to root and shell only
//   su 0 CMD [ARGS]     runs CMD through it, with this terminal's input and output
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>

__attribute__((used)) static _Thread_local _Alignas(64) char tls_align = 1;
#define SOCK "/dev/socket/frameos_su"
enum { MAX = 8192, ARGS = 64 };

static void run(int c) {
    char buf[MAX + 1], ctl[CMSG_SPACE(3 * sizeof(int))];
    struct iovec v = {buf, MAX};
    struct msghdr m = {.msg_iov = &v, .msg_iovlen = 1, .msg_control = ctl, .msg_controllen = sizeof ctl};
    int n = recvmsg(c, &m, 0), fd[3];
    struct cmsghdr *h = CMSG_FIRSTHDR(&m);
    if (n <= 0 || !h || h->cmsg_type != SCM_RIGHTS || h->cmsg_len != CMSG_LEN(sizeof fd)) return;
    memcpy(fd, CMSG_DATA(h), sizeof fd);
    buf[n] = 0;
    char *argv[ARGS + 1];
    int argc = 0;
    for (char *p = buf; p < buf + n && argc < ARGS; p += strlen(p) + 1) argv[argc++] = p;
    argv[argc] = NULL;
    if (!argc) return;
    pid_t pid = fork();
    if (!pid) {
        setsid();
        close(c);
        for (int i = 0; i < 3; i++) dup2(fd[i], i);
        for (int i = 0; i < 3; i++) if (fd[i] > 2) close(fd[i]);
        execvp(argv[0], argv);
        fprintf(stderr, "%s: %s\n", argv[0], strerror(errno));
        _exit(127);
    }
    for (int i = 0; i < 3; i++) close(fd[i]);
    int st = 0;
    waitpid(pid, &st, 0);
    unsigned char code = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
    send(c, &code, 1, MSG_NOSIGNAL);
}

int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "--serve")) {
        const char *e = getenv("ANDROID_SOCKET_frameos_su");
        int s = e ? atoi(e) : -1;
        if (s < 0 || listen(s, 8)) return 1;
        signal(SIGCHLD, SIG_IGN); // connections clean up after themselves
        for (;;) {
            int c = accept(s, NULL, NULL);
            if (c < 0) continue;
            if (!fork()) {
                signal(SIGCHLD, SIG_DFL);
                close(s);
                run(c);
                _exit(0);
            }
            close(c);
        }
    }
    int first = argc > 1 && (!strcmp(argv[1], "0") || !strcmp(argv[1], "root")) ? 2 : 1, n = 0;
    char buf[MAX];
    if (first == argc) argv[--first] = "sh";
    for (int i = first; i < argc; i++) {
        int len = strlen(argv[i]) + 1;
        if (n + len > MAX) return 1;
        memcpy(buf + n, argv[i], len);
        n += len;
    }
    struct sockaddr_un a = {.sun_family = AF_UNIX, .sun_path = SOCK};
    int s = socket(AF_UNIX, SOCK_STREAM, 0), fd[3] = {0, 1, 2};
    if (connect(s, (struct sockaddr *)&a, sizeof a)) {
        perror("su: " SOCK);
        return 1;
    }
    char ctl[CMSG_SPACE(sizeof fd)] = {0};
    struct iovec v = {buf, n};
    struct msghdr m = {.msg_iov = &v, .msg_iovlen = 1, .msg_control = ctl, .msg_controllen = sizeof ctl};
    struct cmsghdr *h = CMSG_FIRSTHDR(&m);
    h->cmsg_level = SOL_SOCKET;
    h->cmsg_type = SCM_RIGHTS;
    h->cmsg_len = CMSG_LEN(sizeof fd);
    memcpy(CMSG_DATA(h), fd, sizeof fd);
    unsigned char code = 1;
    if (sendmsg(s, &m, MSG_NOSIGNAL) != n || recv(s, &code, 1, 0) != 1) return 1;
    return code;
}
