// RabbitBlood's own Windows x64 startup code. It uses no Microsoft header,
// library or object. At run time it calls ucrtbase.dll, the C runtime that is
// part of Windows 10 and later.
#pragma once
typedef unsigned long long u64;
typedef unsigned int u32;

// Run the initializers that C and C++ sources put in .CRT sections. A nonzero
// result is the failure code of a C initializer.
int rb_run_initializers(void);
// A DLL keeps its own exit list, so unloading it runs only its functions.
void rb_start_dll_exit_list(void);
void rb_run_dll_exit_list(void);
