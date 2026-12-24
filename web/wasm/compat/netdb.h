#pragma once
#include <sys/socket.h>
struct addrinfo { int ai_flags, ai_family, ai_socktype, ai_protocol; socklen_t ai_addrlen; struct sockaddr *ai_addr; char *ai_canonname; struct addrinfo *ai_next; };
#define AI_ADDRCONFIG 0
#define AI_NUMERICSERV 0
#define EAI_SYSTEM -11
static inline int getaddrinfo(const char *h, const char *s, const struct addrinfo *a, struct addrinfo **r) { (void)h; (void)s; (void)a; *r = 0; return -4; }
static inline void freeaddrinfo(struct addrinfo *a) { (void)a; }
static inline const char *gai_strerror(int e) { (void)e; return "no hay red en el navegador / no network in the browser"; }
