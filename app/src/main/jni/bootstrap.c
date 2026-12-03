#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define BLKROSET   0x125d
#define ROOTDIR    "/data/user_de/0/df.root.universal"
#define KSUD_STAGE ROOTDIR "/ksud"
#define KSUD       "/data/adb/ksud"
#define PREFS_PATH ROOTDIR "/shared_prefs/dfroot.xml"
#define MODULES_DIR "/data/adb/modules"
#define KO_PATH    ROOTDIR "/kernelsu.ko"
#define KSU_MGR_PROC "/proc/kernelsu_manager"

static int pref_true(const char *buf, const char *key)
{
    char needle[64];
    snprintf(needle, sizeof(needle), "name=\"%s\"", key);
    char *p = strstr(buf, needle);
    if (!p) return 0;
    char *tag_end = strchr(p, '>');
    char *v = strstr(p, "value=\"true\"");
    return v && tag_end && v < tag_end;
}

static int read_prefs(char *su_manager, size_t su_manager_size, int *soft_reboot,
                      int *disable_modules)
{
    int fd = open(PREFS_PATH, O_RDONLY);
    if (fd < 0) return -1;

    char buf[4096];
    int n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return -1;
    buf[n] = '\0';

    char *p = strstr(buf, "name=\"su_manager\">");
    if (!p) return -1;
    p += strlen("name=\"su_manager\">");
    char *end = strchr(p, '<');
    if (!end) return -1;
    size_t len = end - p;
    if (len == 0 || len >= su_manager_size) return -1;
    memcpy(su_manager, p, len);
    su_manager[len] = '\0';

    *soft_reboot = pref_true(buf, "soft_reboot");
    *disable_modules = pref_true(buf, "disable_modules");
    return 0;
}

static int adopt_zygote_env(void)
{
    FILE *f = popen("pidof zygote64 zygote", "r");
    if (!f) return -1;
    int pid = 0;
    fscanf(f, "%d", &pid);
    pclose(f);
    if (!pid) return -1;

    char path[32];
    snprintf(path, sizeof(path), "/proc/%d/environ", pid);
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    static char buf[16384];
    int n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return -1;
    buf[n] = '\0';
    for (char *p = buf, *end = buf + n; p < end; p += strlen(p) + 1)
        putenv(p);
    return 0;
}

static int should_ro(const char *name)
{
    size_t len = strlen(name);
    if (!strcmp(name, "super"))  return 1;
    if (!strcmp(name, "misc"))   return 1;
    if (!strcmp(name, "steady")) return 1;
    if (len >= 2 && name[len - 2] == '_' &&
        (name[len - 1] == 'a' || name[len - 1] == 'b'))
        return 1;
    return 0;
}

static int set_partitions_ro(void)
{
    DIR *dir = opendir("/dev/block/by-name");
    if (!dir) return -1;

    struct dirent *ent;
    while ((ent = readdir(dir))) {
        if (!should_ro(ent->d_name)) continue;
        char path[128];
        snprintf(path, sizeof(path), "/dev/block/by-name/%s", ent->d_name);
        int fd = open(path, O_RDONLY);
        if (fd < 0) continue;
        struct stat st;
        if (fstat(fd, &st) == 0 && S_ISBLK(st.st_mode)) {
            int on = 1;
            ioctl(fd, BLKROSET, &on);
        }
        close(fd);
    }
    closedir(dir);
    return 0;
}

static int late_load_running(void)
{
    DIR *d = opendir("/proc");
    if (!d) return 0;
    struct dirent *e;
    char path[64], buf[256];
    int found = 0;
    while ((e = readdir(d)) != NULL) {
        char *end;
        strtol(e->d_name, &end, 10);
        if (*end) continue;
        snprintf(path, sizeof(path), "/proc/%s/cmdline", e->d_name);
        int fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0) continue;
        int n = read(fd, buf, sizeof(buf) - 1);
        close(fd);
        if (n <= 0) continue;
        buf[n] = '\0';
        for (int i = 0; i < n; i++) if (!buf[i]) buf[i] = ' ';
        if (strstr(buf, "ksud") && strstr(buf, "late-load")) {
            found = 1;
            break;
        }
    }
    closedir(d);
    return found;
}

static int run_ctx(const char *ctx, char *const argv[])
{
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        if (ctx) {
            int fd = open("/proc/self/attr/exec", O_WRONLY);
            if (fd >= 0) { write(fd, ctx, strlen(ctx)); close(fd); }
        }
        execv(argv[0], argv);
        _exit(127);
    }
    int status;
    waitpid(pid, &status, 0);
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

/* Run a command with stdout+stderr captured, in the given SELinux context. */
static int run_capture(const char *ctx, char *const argv[], char *out, size_t out_size)
{
    int fds[2];
    pid_t pid;
    size_t total = 0;

    if (out_size == 0) return -1;
    out[0] = '\0';
    if (pipe(fds) != 0) return -1;

    pid = fork();
    if (pid < 0) { close(fds[0]); close(fds[1]); return -1; }
    if (pid == 0) {
        close(fds[0]);
        dup2(fds[1], STDOUT_FILENO);
        dup2(fds[1], STDERR_FILENO);
        close(fds[1]);
        if (ctx) {
            int fd = open("/proc/self/attr/exec", O_WRONLY);
            if (fd >= 0) { write(fd, ctx, strlen(ctx)); close(fd); }
        }
        execv(argv[0], argv);
        _exit(127);
    }
    close(fds[1]);
    for (;;) {
        char buf[256];
        ssize_t n = read(fds[0], buf, sizeof(buf));
        if (n <= 0) break;
        if (total + (size_t)n >= out_size) n = (ssize_t)(out_size - total - 1);
        if (n <= 0) break;
        memcpy(out + total, buf, (size_t)n);
        total += (size_t)n;
    }
    close(fds[0]);
    int status;
    waitpid(pid, &status, 0);
    out[total] = '\0';
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static void touch(const char *path)
{
    int fd = open(path, O_CREAT | O_WRONLY, 0666);
    if (fd >= 0) close(fd);
}

static int disable_modules(void)
{
    DIR *dir = opendir(MODULES_DIR);
    if (!dir) return -1;
    struct dirent *ent;
    while ((ent = readdir(dir))) {
        if (ent->d_name[0] == '.') continue;
        char path[256];
        snprintf(path, sizeof(path), MODULES_DIR "/%s/disable", ent->d_name);
        touch(path);
    }
    closedir(dir);
    return 0;
}

/* ------------------------------------------------------------------ *
 * KSU-Universal primary-manager switch
 *
 * /proc/kernelsu_manager expects exactly:
 *     <package> <uid> <base.apk path>
 * The kernel validates the writer is root, the package is in the ko's
 * static profile table, and the APK's v2 certificate matches that profile.
 * The manager APK must already be installed (we borrow ksud from it).
 * ------------------------------------------------------------------ */

static int resolve_apk_path(const char *pkg, char *out, size_t out_size)
{
    char buf[1024];
    char *nl;
    if (run_capture("u:r:shell:s0",
                    (char *[]){ "/system/bin/pm", "path", (char *)pkg, NULL },
                    buf, sizeof(buf)) != 0)
        return -1;
    if (strncmp(buf, "package:", 8) != 0) return -1;
    snprintf(out, out_size, "%s", buf + 8);
    nl = strchr(out, '\n');
    if (nl) *nl = '\0';
    if (!out[0]) return -1;
    if (access(out, F_OK) != 0) return -1;
    return 0;
}

static int resolve_uid(const char *pkg, unsigned int *out)
{
    char buf[1024];
    char *uidpos;
    if (run_capture("u:r:shell:s0",
                    (char *[]){ "/system/bin/pm", "list", "packages", "-U",
                                (char *)pkg, NULL },
                    buf, sizeof(buf)) == 0) {
        uidpos = strstr(buf, "uid:");
        if (uidpos) {
            unsigned int uid = (unsigned int)strtoul(uidpos + 4, NULL, 10);
            if (uid) { *out = uid; return 0; }
        }
    }
    char path[192];
    struct stat st;
    snprintf(path, sizeof(path), "/data/data/%s", pkg);
    if (stat(path, &st) != 0) return -1;
    *out = (unsigned int)st.st_uid;
    return 0;
}

static int switch_universal_manager(const char *pkg)
{
    char apk_path[512];
    char payload[768];
    unsigned int uid;
    int fd;
    ssize_t written;

    if (resolve_apk_path(pkg, apk_path, sizeof(apk_path)) != 0) return -1;
    if (resolve_uid(pkg, &uid) != 0) return -1;

    snprintf(payload, sizeof(payload), "%s %u %s", pkg, uid, apk_path);

    fd = open(KSU_MGR_PROC, O_WRONLY);
    if (fd < 0) return -1;
    written = write(fd, payload, strlen(payload));
    close(fd);
    return written == (ssize_t)strlen(payload) ? 0 : -1;
}

int main(void)
{
    touch("/dev/dfm1");
    char su_manager[256];
    int soft_reboot, disable_mods;
    if (read_prefs(su_manager, sizeof(su_manager), &soft_reboot, &disable_mods) != 0) {
        touch("/dev/dfme0");
        return 1;
    }

    touch("/dev/dfm2");
    if (adopt_zygote_env()) touch("/dev/dfmw0");

    touch("/dev/dfm3");
    if (set_partitions_ro()) touch("/dev/dfmw1");

    if (disable_mods) {
        touch("/dev/dfm4");
        if (disable_modules()) { touch("/dev/dfme1"); return 1; }
    }

    /* 1) insmod the KSU-Universal ko staged by the Java layer (per-KMI). */
    int ko_loaded = 0;
    touch("/dev/dfm5");
    if (access(KO_PATH, F_OK) == 0) {
        if (run_ctx(NULL, (char *[]){ KSUD_STAGE, "insmod", KO_PATH, NULL }) == 0) {
            touch("/dev/dfka2");
            ko_loaded = 1;
        } else {
            touch("/dev/dfkew");
        }
    } else {
        /* No external ko: fall back to the ko embedded in the borrowed ksud. */
        touch("/dev/dfka0");
        ko_loaded = 1;
    }

    /* 2) late-load: start the SU daemon borrowed from the selected manager.
     * Recent ksud (uapi 6) performs its magica-compatible property/module
     * setup only when --post-magica is present; without it late-load returns
     * before the daemon is fully initialized, so the manager handshake hangs
     * on the splash screen. Match the manager's own usage string:
     *   late-load --post-magica --package-name <pkg>
     */
    int late_rc = run_ctx(NULL, (char *[]){ KSUD_STAGE, "late-load",
        "--post-magica", "--package-name", su_manager, NULL });

    if (late_rc == 0 || ko_loaded) {
        touch("/dev/dfm6");
        touch("/dev/dfm9");

        /* 3) Switch the universal ko's primary manager profile. */
        if (ko_loaded) {
            if (switch_universal_manager(su_manager) == 0) {
                touch("/dev/dfku0");
                /* Manager holds a ksu fd from the old profile; restart it so it
                 * re-reads version/feature from the new profile. */
                run_ctx(NULL, (char *[]){ "/system/bin/am", "force-stop",
                    su_manager, NULL });
            } else {
                touch("/dev/dfkue");
            }
        }

        /* 4) Launch the manager (LAUNCHER intent). */
        if (access("/system/bin/monkey", X_OK) == 0) {
            run_ctx("u:r:shell:s0", (char *[]){ "/system/bin/monkey", "-p",
                su_manager, "-c", "android.intent.category.LAUNCHER", "1", NULL });
        } else {
            run_ctx("u:r:shell:s0", (char *[]){ "/system/bin/am", "start",
                "-a", "android.intent.action.MAIN",
                "-c", "android.intent.category.LAUNCHER",
                "-p", su_manager, NULL });
        }

        if (soft_reboot) {
            while (late_load_running()) sleep(1);
            run_ctx("u:r:ksu:s0", (char *[]){ KSUD, "soft-reboot", NULL });
        }
    } else {
        touch("/dev/dfme2");
    }

    return 0;
}
