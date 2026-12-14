#pragma once
#include <stddef.h>
char *getenv(const char *); unsigned long long strtoull(const char *, char **, int); int atoi(const char *); void exit(int) __attribute__((noreturn));
