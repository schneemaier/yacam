/*
 * envsubst - Lightweight GNU envsubst drop-in for YaCAM templates
 *
 * Reads stdin and substitutes $VAR and ${VAR} references with their values
 * from the process environment (unset variables expand to empty string,
 * matching GNU gettext envsubst behavior).
 */

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int is_var_start(int c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

static int is_var_char(int c) {
    return is_var_start(c) || (c >= '0' && c <= '9');
}

static void emit_var(const char *name) {
    const char *val = getenv(name);
    if (val) {
        fputs(val, stdout);
    }
}

int main(void) {
    int c;
    while ((c = getchar()) != EOF) {
        if (c != '$') {
            putchar(c);
            continue;
        }

        int next = getchar();
        if (next == EOF) {
            putchar('$');
            break;
        }

        if (next == '{') {
            char name[256];
            size_t len = 0;
            int valid = 1;
            int ch;
            while ((ch = getchar()) != EOF && ch != '}') {
                if ((len == 0 && !is_var_start(ch)) || (len > 0 && !is_var_char(ch)) || len + 1 >= sizeof(name)) {
                    valid = 0;
                }
                if (len + 1 < sizeof(name)) {
                    name[len++] = (char)ch;
                }
            }
            name[len] = '\0';
            if (ch == '}' && valid && len > 0) {
                emit_var(name);
            } else {
                fputs("${", stdout);
                fputs(name, stdout);
                if (ch == '}') {
                    putchar('}');
                }
            }
        } else if (is_var_start(next)) {
            char name[256];
            size_t len = 0;
            name[len++] = (char)next;
            int ch;
            while ((ch = getchar()) != EOF && is_var_char(ch)) {
                if (len + 1 < sizeof(name)) {
                    name[len++] = (char)ch;
                }
            }
            name[len] = '\0';
            emit_var(name);
            if (ch != EOF) {
                ungetc(ch, stdin);
            }
        } else {
            putchar('$');
            ungetc(next, stdin);
        }
    }
    return ferror(stdout) ? 1 : 0;
}
