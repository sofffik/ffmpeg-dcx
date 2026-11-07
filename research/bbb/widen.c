/* widen: 8-bit samples <-> 32-bit words holding the same integer (stdin -> stdout).
 *   widen      : each byte v becomes the 32-bit little-endian word v
 *   widen -r   : each 32-bit word becomes one byte (fails if a word is > 255)
 * Lets the dcx codec (32-bit) code 8-bit colour video losslessly as small integers. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <fcntl.h>
#ifdef _WIN32
#include <io.h>
#endif
int main(int argc, char **argv) {
    static uint8_t in[1 << 20]; static uint32_t w[1 << 20]; static uint8_t out[1 << 20];
    int rev = argc > 1 && !strcmp(argv[1], "-r"); size_t n, i;
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY); _setmode(_fileno(stdout), _O_BINARY);
#endif
    if (!rev) {
        while ((n = fread(in, 1, sizeof in, stdin)) > 0) {
            for (i = 0; i < n; i++) w[i] = in[i];
            if (fwrite(w, 4, n, stdout) != n) return 1;
        }
    } else {
        while ((n = fread(w, 4, 1 << 20, stdin)) > 0) {
            for (i = 0; i < n; i++) { if (w[i] > 255) { fprintf(stderr, "value > 255\n"); return 2; } out[i] = (uint8_t)w[i]; }
            if (fwrite(out, 1, n, stdout) != n) return 1;
        }
    }
    return 0;
}
