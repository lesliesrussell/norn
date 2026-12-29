#define main norn_unused_main
#include "native_runtime.c"
#undef main

void norn_entry(Env *env) { (void)env; }

int main(int argc, char **argv) {
    _Alignas(8) static const char text[] = "01234567";
    if (argc == 2) {
        /* Deliberately bypass the typed API to test its debug diagnostics. */
        if (strcmp(argv[1], "released") == 0) {
            ValueBuilder builder;
            start_building_values(&builder);
            const NornString *word = read_counted_string(text);
            finish_building_values(&builder);
            nr_release_string(word);
        } else {
            nr_retain_string((const NornString *)(text + atoi(argv[1])));
        }
        return 1;
    }

    for (size_t i = 0; i < 8; ++i) {
        const NornString *literal = static_string(text + i);
        if ((uintptr_t)literal & 7 || strcmp(string_text(literal), text + i)) return 1;
        nr_retain_string(literal);
        nr_release_string(literal);

        ValueBuilder builder;
        start_building_values(&builder);
        const NornString *copy = read_counted_string(text + i);
        if (!string_box_word(copy) || !nr_string_equal(copy, literal)) return 1;
        nr_retain_string(copy);
        finish_building_values(&builder);
        nr_release_string(copy);
    }
    release_managed_storage();
    return 0;
}
