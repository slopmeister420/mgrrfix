// offline check of the menu label builder: extends each .mcd given and writes <file>.out for
// tools/mcd_check.py to read back.
//   mcdtest.exe <messoption.mcd>...
#include "mcd.h"

#include <cstdarg>
#include <cstdio>
#include <string>
#include <vector>
#include <windows.h>

namespace fixlog {
void Write(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
}
} // namespace fixlog

int main(int argc, char** argv)
{
    const std::vector<std::string> labels = {"3440x1440 (21:9)", "2560x1080 (21:9)", "1920x1080 (16:9)",
                                             "800x600 (4:3)", "5120x1440 (32:9)", "1280x1024 (5:4)"};
    int bad = 0;
    for (int i = 1; i < argc; ++i) {
        FILE* f = fopen(argv[i], "rb");
        if (!f) {
            printf("%s: cannot open\n", argv[i]);
            ++bad;
            continue;
        }
        std::vector<uint8_t> b;
        int c;
        while ((c = fgetc(f)) != EOF)
            b.push_back(static_cast<uint8_t>(c));
        fclose(f);
        const std::vector<uint8_t> nb = mcd::AddLabels(b.data(), labels);
        printf("%s: %zu -> %zu\n", argv[i], b.size(), nb.size());
        if (nb.empty()) {
            ++bad;
            continue;
        }
        const std::string out = std::string(argv[i]) + ".out";
        f = fopen(out.c_str(), "wb");
        fwrite(nb.data(), 1, nb.size(), f);
        fclose(f);
    }
    return bad;
}
