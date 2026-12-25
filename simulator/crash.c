// Prints a stack trace after a crash (function names need the diagnostic build: build.py diag).
#include <windows.h>
#include <dbghelp.h>
#include <stdio.h>

static LONG WINAPI crash_handler(EXCEPTION_POINTERS *e)
{
    HANDLE p = GetCurrentProcess();
    CONTEXT *c = e->ContextRecord;
    STACKFRAME s = {.AddrPC = {c->Eip, 0, AddrModeFlat}, .AddrFrame = {c->Ebp, 0, AddrModeFlat}, .AddrStack = {c->Esp, 0, AddrModeFlat}};
    char path_buf[300], search_dir[300];
    printf("CRASH %08lx at %p, data %p\n", e->ExceptionRecord->ExceptionCode, e->ExceptionRecord->ExceptionAddress, (void *)e->ExceptionRecord->ExceptionInformation[1]);
    GetModuleFileNameA(NULL, path_buf, 300);
    strcpy(search_dir, path_buf), *strrchr(search_dir, '\\') = 0;
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_DEBUG);
    if (!SymInitialize(p, search_dir, FALSE)) printf("SymInitialize: %lu\n", GetLastError());
    DWORD image_base = (DWORD)GetModuleHandle(NULL);
    if (!SymLoadModule(p, NULL, path_buf, NULL, image_base, 0)) printf("SymLoadModule: %lu\n", GetLastError());
    IMAGEHLP_MODULE m = {.SizeOfStruct = sizeof m};
    if (SymGetModuleInfo(p, image_base, &m)) printf("symbols: type %d, %s\n", m.SymType, m.LoadedImageName);
    for (int i = 0; i < 14 && StackWalk(IMAGE_FILE_MACHINE_I386, p, GetCurrentThread(), &s, c, NULL, SymFunctionTableAccess, SymGetModuleBase, NULL) && s.AddrPC.Offset; i++) {
        char b[sizeof(SYMBOL_INFO) + 200] = {0};
        SYMBOL_INFO *n = (SYMBOL_INFO *)b;
        DWORD64 d = 0;
        DWORD dl = 0;
        IMAGEHLP_LINE l = {.SizeOfStruct = sizeof l};
        n->SizeOfStruct = sizeof *n, n->MaxNameLen = 199;
        BOOL ok = SymFromAddr(p, s.AddrPC.Offset, &d, n);
        int present = SymGetLineFromAddr(p, s.AddrPC.Offset, &dl, &l);
        printf("  %08lx (+%06lx) %s +%d  %s:%lu\n", s.AddrPC.Offset, s.AddrPC.Offset - image_base, ok ? n->Name : "?", (int)d, present ? l.FileName : "?", present ? l.LineNumber : 0);
    }
    fflush(stdout);
    ExitProcess(3);
}

__attribute__((constructor)) static void install(void) { SetUnhandledExceptionFilter(crash_handler); }
