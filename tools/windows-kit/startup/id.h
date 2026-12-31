#pragma once
struct interface_id { unsigned a; unsigned short b, c; unsigned char d[8]; };
#ifndef NAME
#define NAME(name) name
#endif
#define ID(name, a, b, c, ...) const struct interface_id NAME(name) = {a, b, c, {__VA_ARGS__}}
