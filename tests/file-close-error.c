#define main norn_unused_main
#include "native_runtime.c"
#undef main

void norn_entry(Env *env) { (void)env; }

int main(void) {
    const NornString *path = static_string("/dev/null");
    FileResult opened = nr_file_open(path, 0, "R1:;");
    if (opened.status) return 1;
    NativeFile *file = (NativeFile *)(uintptr_t)opened.word;
    if (close(fileno(file->stream)) != 0) return 1;
    FileResult closed = nr_file_close(file, "R1:;");
    if (!closed.status) return 1;
    NativeRecord *error = (NativeRecord *)(uintptr_t)closed.word;
    int passed = !strcmp(error->variant, "io-failure") && (int64_t)error->fields[1].word == EBADF;
    nr_record_release(error);
    return !passed;
}
