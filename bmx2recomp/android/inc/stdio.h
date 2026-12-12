#pragma once
#include <stddef.h>
#include <stdarg.h>
typedef struct __sFILE FILE;
extern FILE *stderr;
int fprintf(FILE *, const char *, ...); int snprintf(char *, size_t, const char *, ...); FILE *fopen(const char *, const char *); int fclose(FILE *); size_t fwrite(const void *, size_t, size_t, FILE *);
