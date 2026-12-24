// El navegador no tiene terminal: las teclas llegan por la entrada estándar tal cual.
#pragma once
typedef unsigned int tcflag_t;
struct termios { tcflag_t c_lflag; unsigned char c_cc[32]; };
enum { ICANON = 2, ECHO = 8, VMIN = 6, VTIME = 5, TCSANOW = 0 };
static inline int tcgetattr(int fd, struct termios *t) { (void)fd; (void)t; return -1; }
static inline int tcsetattr(int fd, int a, const struct termios *t) { (void)fd; (void)a; (void)t; return -1; }
