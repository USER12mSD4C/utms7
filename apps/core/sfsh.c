#include "../../lib/libc.h"
#include "../../include/syscall.h"

#define MAX_LINE 512
#define MAX_TOKENS 64
#define MAX_ARGS 32

#define COL_RESET 0x07
#define COL_USER  0x0B
#define COL_PATH  0x0A
#define COL_BRACE 0x0D
#define COL_ERR   0x0C
#define COL_DIR   0x0B
#define COL_OK    0x0A

typedef struct {
    int pid;
    int ppid;
    char name[32];
    int state;
} ps_entry_t;

static char cwd[256] = "/";
static char heredoc_file[64];
static int last_status = 0;
static char status_buf[32];

static void update_status(int code) {
    if (code < 0) code = 1;
    last_status = code;
}

static void expand_shell_vars(char **tokens, int count) {
    snprintf(status_buf, sizeof(status_buf), "%d", last_status);
    for (int i = 0; i < count; i++) {
        if (strcmp(tokens[i], "$?") == 0) {
            tokens[i] = status_buf;
        }
    }
}

static void out(const char *s) {
    write(1, s, strlen(s));
}

static void put_u64(unsigned long long v) {
    char buf[24];
    int i = 0;

    if (v == 0) {
        out("0");
        return;
    }

    while (v > 0) {
        buf[i++] = (char)('0' + (v % 10));
        v /= 10;
    }

    while (i-- > 0) {
        char c = buf[i];
        write(1, &c, 1);
    }
}

static void refresh_cwd(void) {
    if (!getcwd(cwd, sizeof(cwd))) {
        strcpy(cwd, "/");
    }
}

static void print_prompt(void) {
    char p[300];

    if (cwd[0] == '/' && cwd[1] == '\0') {
        strcpy(p, "~");
    } else if (cwd[0] == '/') {
        p[0] = '~';
        strcpy(p + 1, cwd);
    } else {
        strcpy(p, cwd);
    }

    set_color(COL_BRACE, 0);
    out("{");
    set_color(COL_USER, 0);
    out("user@utms");
    set_color(COL_RESET, 0);
    out("; ");
    set_color(COL_PATH, 0);
    out(p);
    set_color(COL_BRACE, 0);
    out("}");
    set_color(COL_OK, 0);
    out("$ ");
    set_color(COL_RESET, 0);
}

static int cmd_help(int argc, char **argv) {
    (void)argc;
    (void)argv;

    out("UTMS7 shell commands:\n");
    out("  help          this list\n");
    out("  exit          leave shell\n");
    out("  clear         clear screen\n");
    out("  echo <args>   print args\n");
    out("  pwd           current directory\n");
    out("  cd <dir>      change directory\n");
    out("  ls [dir]      list directory\n");
    out("  cat [files]   copy input/files to output\n");
    out("  mkdir <dir>   create directory\n");
    out("  touch <file>  create file\n");
    out("  rm <path>     remove file or directory\n");
    out("  ps            process list\n");
    out("  mem           memory usage\n");
    out("  uptime        seconds since boot\n");
    out("  uname         system info\n");
    out("\nRedirection:\n");
    out("  cmd > file\n");
    out("  cmd >> file\n");
    out("  cmd < file\n");
    out("  cmd <<EOF\n");

    return 0;
}

static int cmd_exit(int argc, char **argv) {
    (void)argc;
    (void)argv;
    _exit(0);
    return 0;
}

static int cmd_clear(int argc, char **argv) {
    (void)argc;
    (void)argv;
    clear_screen();
    return 0;
}

static int cmd_echo(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        out(argv[i]);
        if (i < argc - 1) out(" ");
    }
    out("\n");
    return 0;
}

static int cmd_pwd(int argc, char **argv) {
    (void)argc;
    (void)argv;

    refresh_cwd();
    out(cwd);
    out("\n");
    return 0;
}

static int cmd_cd(int argc, char **argv) {
    int res;

    if (argc < 2) {
        res = chdir("/");
    } else {
        res = chdir(argv[1]);
    }

    if (res != 0) {
        set_color(COL_ERR, 0);
        out("cd: cannot change directory: ");
        if (argc < 2) out("/");
        else out(argv[1]);
        out("\n");
        set_color(COL_RESET, 0);
        return -1;
    }

    refresh_cwd();
    return 0;
}

static int cmd_ls(int argc, char** argv) {
    const char* path = (argc > 1) ? argv[1] : cwd;
    DIR *dir = opendir(path);
    if (!dir) {
        set_color(COL_ERR, 0);
        out("ls: cannot access '");
        out(path);
        out("'\n");
        set_color(COL_RESET, 0);
        return -1;
    }

    struct linux_dirent64 *ent;
    while ((ent = readdir(dir)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;

        if (ent->d_type == 4) {
            set_color(COL_DIR, 0);
            out(ent->d_name);
            out("/\n");
        } else {
            set_color(COL_RESET, 0);
            out(ent->d_name);
            char full_path[512];
            if (strcmp(path, "/") == 0) {
                snprintf(full_path, sizeof(full_path), "/%s", ent->d_name);
            } else {
                snprintf(full_path, sizeof(full_path), "%s/%s", path, ent->d_name);
            }
            struct stat st;
            if (stat(full_path, &st) == 0) {
                out("  ");
                put_u64(st.st_size);
                out(" B");
            }
            out("\n");
        }
    }
    closedir(dir);

    set_color(COL_RESET, 0);
    return 0;
}

static int cat_fd(int fd) {
    char buf[512];
    ssize_t r;

    while ((r = read(fd, buf, sizeof(buf))) > 0) {
        if (write(1, buf, (size_t)r) != r) {
            return -1;
        }
    }

    return (r < 0) ? -1 : 0;
}

static int cmd_cat(int argc, char **argv) {
    if (argc == 1) {
        return cat_fd(0);
    }

    int ret = 0;

    for (int i = 1; i < argc; i++) {
        int fd = open(argv[i], O_RDONLY);
        if (fd < 0) {
            set_color(COL_ERR, 0);
            out("cat: cannot open ");
            out(argv[i]);
            out("\n");
            set_color(COL_RESET, 0);
            ret = -1;
            continue;
        }

        if (cat_fd(fd) != 0) ret = -1;
        close(fd);
    }

    return ret;
}

static int cmd_mkdir(int argc, char **argv) {
    if (argc < 2) {
        out("usage: mkdir <dir>\n");
        return -1;
    }

    if (mkdir(argv[1], 0755) != 0) {
        set_color(COL_ERR, 0);
        out("mkdir: failed\n");
        set_color(COL_RESET, 0);
        return -1;
    }

    return 0;
}

static int cmd_touch(int argc, char **argv) {
    if (argc < 2) {
        out("usage: touch <file>\n");
        return -1;
    }

    int fd = open(argv[1], O_WRONLY | O_CREAT, 0644);
    if (fd < 0) {
        set_color(COL_ERR, 0);
        out("touch: failed\n");
        set_color(COL_RESET, 0);
        return -1;
    }

    close(fd);
    return 0;
}

static int cmd_rm(int argc, char **argv) {
    if (argc < 2) {
        out("usage: rm <path>\n");
        return -1;
    }

    if (unlink(argv[1]) != 0 && rmdir(argv[1]) != 0) {
        set_color(COL_ERR, 0);
        out("rm: cannot remove ");
        out(argv[1]);
        out("\n");
        set_color(COL_RESET, 0);
        return -1;
    }

    return 0;
}

static int cmd_ps(int argc, char **argv) {
    (void)argc;
    (void)argv;

    ps_entry_t ents[32];
    long n = syscall(uSYS_ps, (long)ents, 32, 0, 0, 0, 0);

    if (n <= 0) {
        out("no processes\n");
        return 0;
    }

    out("PID  PPID  ST  NAME\n");

    for (long i = 0; i < n; i++) {
        put_u64((unsigned long long)ents[i].pid);
        out("    ");
        put_u64((unsigned long long)ents[i].ppid);
        out("    ");

        switch (ents[i].state) {
            case 1:
                out("R   ");
                break;
            case 2:
                out("R   ");
                break;
            case 3:
                out("S   ");
                break;
            case 4:
                out("B   ");
                break;
            case 5:
                out("Z   ");
                break;
            default:
                out("?   ");
                break;
        }

        out(ents[i].name);
        out("\n");
    }

    return 0;
}

static int cmd_mem(int argc, char **argv) {
    (void)argc;
    (void)argv;

    unsigned long long t = 0;
    unsigned long long u = 0;
    unsigned long long f = 0;

    syscall(uSYS_meminfo, (long)&t, (long)&u, (long)&f, 0, 0, 0);

    out("total: ");
    put_u64(t / 1024);
    out(" KB\n");

    out("used:  ");
    put_u64(u / 1024);
    out(" KB\n");

    out("free:  ");
    put_u64(f / 1024);
    out(" KB\n");

    return 0;
}

static int cmd_uptime(int argc, char **argv) {
    (void)argc;
    (void)argv;

    unsigned long ticks = (unsigned long)syscall(uSYS_gettime, 0, 0, 0, 0, 0, 0);
    unsigned long s = ticks / 1000;
    unsigned long h = s / 3600;
    unsigned long m = (s % 3600) / 60;
    unsigned long sec = s % 60;

    out("up ");

    if (h) {
        put_u64(h);
        out("h ");
    }

    if (h || m) {
        put_u64(m);
        out("m ");
    }

    put_u64(sec);
    out("s\n");

    return 0;
}

static int cmd_uname(int argc, char **argv) {
    (void)argc;
    (void)argv;

    out("UTMS7 0.2 x86_64 hybrid kernel\n");
    return 0;
}

static int is_builtin(const char *name) {
    if (strcmp(name, "help") == 0) return 1;
    if (strcmp(name, "exit") == 0) return 1;
    if (strcmp(name, "clear") == 0) return 1;
    if (strcmp(name, "echo") == 0) return 1;
    if (strcmp(name, "pwd") == 0) return 1;
    if (strcmp(name, "cd") == 0) return 1;
    return 0;
}

static int run_builtin(int argc, char **argv) {
    if (strcmp(argv[0], "help") == 0) return cmd_help(argc, argv);
    if (strcmp(argv[0], "exit") == 0) return cmd_exit(argc, argv);
    if (strcmp(argv[0], "clear") == 0) return cmd_clear(argc, argv);
    if (strcmp(argv[0], "echo") == 0) return cmd_echo(argc, argv);
    if (strcmp(argv[0], "pwd") == 0) return cmd_pwd(argc, argv);
    if (strcmp(argv[0], "cd") == 0) return cmd_cd(argc, argv);
    return -1;
}

static int run_builtin_with_redirect(int argc, char **argv, int in_fd, int out_fd) {
    int saved_in = -1;
    int saved_out = -1;

    if (in_fd != 0) {
        saved_in = dup(0);
        dup2(in_fd, 0);
        close(in_fd);
    }

    if (out_fd != 1) {
        saved_out = dup(1);
        dup2(out_fd, 1);
        dup2(out_fd, 2);
        close(out_fd);
    }

    int ret = run_builtin(argc, argv);

    if (saved_in >= 0) {
        dup2(saved_in, 0);
        close(saved_in);
    }

    if (saved_out >= 0) {
        dup2(saved_out, 1);
        dup2(saved_out, 2);
        close(saved_out);
    }

    return ret;
}

static int run_external(int argc, char **argv, int in_fd, int out_fd) {
    int pid = fork();

    if (pid == 0) {
        syscall(uSYS_setpgid, getpid(), getpid(), 0, 0, 0, 0);

        if (in_fd != 0) {
            dup2(in_fd, 0);
            close(in_fd);
        }

        if (out_fd != 1) {
            dup2(out_fd, 1);
            dup2(out_fd, 2);
            close(out_fd);
        }

        if (strchr(argv[0], '/')) {
            execve(argv[0], argv, environ);
        } else {
            char path[256];

            strcpy(path, "./");
            strcat(path, argv[0]);
            execve(path, argv, environ);

            strcpy(path, "/bin/");
            strcat(path, argv[0]);
            execve(path, argv, environ);

            strcpy(path, "/sbin/");
            strcat(path, argv[0]);
            execve(path, argv, environ);

            execve(argv[0], argv, environ);
        }

        set_color(COL_ERR, 0);
        out("sh: ");
        out(argv[0]);
        out(": command not found\n");
        set_color(COL_RESET, 0);
        _exit(127);
    }

    if (pid > 0) {
        syscall(uSYS_set_term_pgid, pid, 0, 0, 0, 0, 0);

        if (in_fd != 0) close(in_fd);
        if (out_fd != 1) close(out_fd);

        int status;
        waitpid(pid, &status, 0);

        syscall(uSYS_set_term_pgid, getpid(), 0, 0, 0, 0, 0);
        return status;
    }

    if (in_fd != 0) close(in_fd);
    if (out_fd != 1) close(out_fd);

    set_color(COL_ERR, 0);
    out("sh: fork failed\n");
    set_color(COL_RESET, 0);

    return -1;
}

static int make_heredoc_file(void) {
    int fd = open(".heredoc", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        close(fd);
        strcpy(heredoc_file, ".heredoc");
        return 0;
    }

    fd = open("/tmp/.heredoc", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        close(fd);
        strcpy(heredoc_file, "/tmp/.heredoc");
        return 0;
    }

    return -1;
}

static int collect_heredoc(const char *delim, const char *path) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return -1;

    char hline[MAX_LINE];
    int hpos = 0;
    char c;

    out("> ");

    while (1) {
        if (read(0, &c, 1) <= 0) continue;

        if (c == '\n' || c == '\r') {
            write(1, "\n", 1);
            hline[hpos] = '\0';

            if (strcmp(hline, delim) == 0) break;

            write(fd, hline, (size_t)hpos);
            write(fd, "\n", 1);

            hpos = 0;
            out("> ");
        } else if (c == '\b' || c == 0x7F) {
            if (hpos > 0) {
                hpos--;
                write(1, "\b \b", 3);
            }
        } else if (c >= 32 && c <= 126) {
            if (hpos < MAX_LINE - 1) {
                hline[hpos++] = c;
                write(1, &c, 1);
            }
        }
    }

    close(fd);
    return 0;
}

static char history[10][MAX_LINE];
static int history_count = 0;
static int history_pos = 0;

static void history_add(const char *line) {
    if (history_count < 10) {
        strcpy(history[history_count++], line);
    } else {
        for (int i = 0; i < 9; i++) {
            strcpy(history[i], history[i + 1]);
        }
        strcpy(history[9], line);
    }
    history_pos = history_count;
}

static void insert_char(char *line, int *pos, int *len, char c) {
    if (*len >= MAX_LINE - 1) return;
    for (int i = *len; i > *pos; i--) {
        line[i] = line[i - 1];
    }
    line[*pos] = c;
    (*pos)++;
    (*len)++;
    line[*len] = '\0';

    for (int i = *pos - 1; i < *len; i++) {
        write(1, &line[i], 1);
    }

    for (int i = 0; i < *len - *pos; i++) {
        write(1, "\b", 1);
    }
}

static void delete_char(char *line, int *pos, int *len) {
    if (*pos >= *len) return;
    for (int i = *pos; i < *len - 1; i++) {
        line[i] = line[i + 1];
    }
    (*len)--;
    line[*len] = '\0';

    write(1, "\b", 1);
    for (int i = *pos; i < *len; i++) {
        write(1, &line[i], 1);
    }
    write(1, " ", 1);

    for (int i = 0; i <= *len - *pos; i++) {
        write(1, "\b", 1);
    }
}

static void move_cursor_left(char *line, int *pos, int len) {
    if (*pos > 0) {
        (*pos)--;
        write(1, "\b", 1);
    }
    (void)len;
    (void)line;
}

static void move_cursor_right(char *line, int *pos, int len) {
    if (*pos < len) {
        write(1, &line[*pos], 1);
        (*pos)++;
    }
}

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;

    set_color(COL_RESET, 0);
    refresh_cwd();
    out("UTMS7 shell ready. Type 'help'.\n");

    char line[MAX_LINE];

    while (1) {
        print_prompt();

        int pos = 0;
        int len = 0;
        int escape_state = 0;
        char c;

        line[0] = '\0';

        while (1) {
            if (read(0, &c, 1) <= 0) continue;

            if (escape_state == 1) {
                if (c == '[') {
                    escape_state = 2;
                    continue;
                }
                escape_state = 0;
            } else if (escape_state == 2) {
                escape_state = 0;
                if (c == 'A') {
                    if (history_pos > 0) {
                        history_pos--;
                        for (int i = 0; i < pos; i++) write(1, "\b", 1);
                        for (int i = 0; i < len; i++) write(1, " ", 1);
                        for (int i = 0; i < len; i++) write(1, "\b", 1);

                        strcpy(line, history[history_pos]);
                        len = strlen(line);
                        pos = len;
                        write(1, line, len);
                    }
                } else if (c == 'B') {
                    if (history_pos < history_count - 1) {
                        history_pos++;
                        for (int i = 0; i < pos; i++) write(1, "\b", 1);
                        for (int i = 0; i < len; i++) write(1, " ", 1);
                        for (int i = 0; i < len; i++) write(1, "\b", 1);

                        strcpy(line, history[history_pos]);
                        len = strlen(line);
                        pos = len;
                        write(1, line, len);
                    } else if (history_pos == history_count - 1) {
                        history_pos++;
                        for (int i = 0; i < pos; i++) write(1, "\b", 1);
                        for (int i = 0; i < len; i++) write(1, " ", 1);
                        for (int i = 0; i < len; i++) write(1, "\b", 1);

                        line[0] = '\0';
                        len = 0;
                        pos = 0;
                    }
                } else if (c == 'C') {
                    move_cursor_right(line, &pos, len);
                } else if (c == 'D') {
                    move_cursor_left(line, &pos, len);
                }
                continue;
            }

            if (c == 0x1B) {
                escape_state = 1;
                continue;
            }

            if (c == '\b' || c == 0x7F) {
                if (pos > 0) {
                    pos--;
                    delete_char(line, &pos, &len);
                }
                continue;
            }

            if (c == '\n' || c == '\r') {
                line[len] = '\0';
                write(1, "\n", 1);
                break;
            }

            if (c >= 32 && c <= 126) {
                if (len < MAX_LINE - 1) {
                    insert_char(line, &pos, &len, c);
                }
            }
        }

        if (len == 0) continue;

        history_add(line);

        char *tokens[MAX_TOKENS];
        int targc = 0;
        char *p = line;

        while (*p && targc < MAX_TOKENS - 1) {
            while (*p == ' ' || *p == '\t') p++;
            if (!*p) break;

            tokens[targc++] = p;

            while (*p && *p != ' ' && *p != '\t') p++;

            if (*p) *p++ = '\0';
        }

        tokens[targc] = NULL;

        for (int i = 0; i < targc; i++) {
            int len = strlen(tokens[i]);
            if (len >= 2 && (tokens[i][0] == '\'' || tokens[i][0] == '"')) {
                if (tokens[i][len - 1] == tokens[i][0]) {
                    tokens[i][len - 1] = '\0';
                    tokens[i]++;
                }
            }
        }

        expand_shell_vars(tokens, targc);
        char *cmd_argv[MAX_ARGS + 1];
        int cmd_argc = 0;

        int in_fd = 0;
        int out_fd = 1;

        int heredoc = 0;
        char *heredoc_delim = NULL;

        int parse_error = 0;

        for (int i = 0; i < targc; i++) {
            if (strcmp(tokens[i], ">") == 0) {
                if (i + 1 >= targc) {
                    parse_error = 1;
                    break;
                }

                if (out_fd > 1) close(out_fd);

                out_fd = open(tokens[++i], O_WRONLY | O_CREAT | O_TRUNC, 0644);
                if (out_fd < 0) {
                    parse_error = 1;
                    break;
                }
            } else if (strcmp(tokens[i], ">>") == 0) {
                if (i + 1 >= targc) {
                    parse_error = 1;
                    break;
                }

                if (out_fd > 1) close(out_fd);

                out_fd = open(tokens[++i], O_WRONLY | O_CREAT | O_APPEND, 0644);
                if (out_fd < 0) {
                    parse_error = 1;
                    break;
                }
            } else if (strcmp(tokens[i], "<") == 0) {
                if (i + 1 >= targc) {
                    parse_error = 1;
                    break;
                }

                if (in_fd != 0) close(in_fd);

                in_fd = open(tokens[++i], O_RDONLY);
                if (in_fd < 0) {
                    parse_error = 1;
                    break;
                }
            } else if (strcmp(tokens[i], "<<") == 0) {
                if (i + 1 >= targc) {
                    parse_error = 1;
                    break;
                }

                heredoc = 1;
                heredoc_delim = tokens[++i];
            } else {
                if (cmd_argc < MAX_ARGS) cmd_argv[cmd_argc++] = tokens[i];
            }
        }

        cmd_argv[cmd_argc] = NULL;

        if (parse_error || cmd_argc == 0) {
            if (in_fd != 0) close(in_fd);
            if (out_fd > 1) close(out_fd);

            set_color(COL_ERR, 0);
            out("sh: parse error\n");
            set_color(COL_RESET, 0);
            update_status(1);
            continue;
        }

        heredoc_file[0] = '\0';

        if (heredoc) {
            if (make_heredoc_file() != 0) {
                if (in_fd != 0) close(in_fd);
                if (out_fd > 1) close(out_fd);

                set_color(COL_ERR, 0);
                out("sh: cannot create heredoc file\n");
                set_color(COL_RESET, 0);
                update_status(1);
                continue;
            }

            if (collect_heredoc(heredoc_delim, heredoc_file) != 0) {
                if (in_fd != 0) close(in_fd);
                if (out_fd > 1) close(out_fd);
                if (heredoc_file[0]) unlink(heredoc_file);

                set_color(COL_ERR, 0);
                out("sh: heredoc failed\n");
                set_color(COL_RESET, 0);
                update_status(1);
                continue;
            }

            if (in_fd != 0) close(in_fd);

            in_fd = open(heredoc_file, O_RDONLY);
            if (in_fd < 0) {
                if (out_fd > 1) close(out_fd);
                unlink(heredoc_file);

                set_color(COL_ERR, 0);
                out("sh: cannot open heredoc file\n");
                set_color(COL_RESET, 0);
                update_status(1);
                continue;
            }
        }

        if (is_builtin(cmd_argv[0])) {
            update_status(run_builtin_with_redirect(cmd_argc, cmd_argv, in_fd, out_fd));
        } else {
            update_status(run_external(cmd_argc, cmd_argv, in_fd, out_fd));
        }

        if (heredoc_file[0]) {
            unlink(heredoc_file);
            heredoc_file[0] = '\0';
        }

        set_color(COL_RESET, 0);
    }

    return 0;
}
