/*
 * Build-time guard for the AppImage: decompress a bzip2 payload through the
 * libbz2 that the AppImage bundles (linked via -L<extracted>/usr/lib and
 * resolved at runtime through LD_LIBRARY_PATH). Catches corrupted or
 * mis-bundled libbz2 copies before they ship - a field crash inside
 * BZ2_bzDecompressInit turned out not to be reproducible against a healthy
 * bundle, and an intact-but-shipped library is exactly what this verifies.
 *
 * Usage: bz2probe <file.bz2>   (exit 0 = decompressed fine)
 */
#include <bzlib.h>
#include <stdio.h>
#include <stdlib.h>

int main (int argc, char **argv)
{
    if (argc < 2) {
        fprintf (stderr, "usage: %s <file.bz2>\n", argv[0]);
        return 2;
    }
    FILE *f = fopen (argv[1], "rb");
    if (!f) {
        fprintf (stderr, "cannot open %s\n", argv[1]);
        return 2;
    }
    fseek (f, 0, SEEK_END);
    const long n = ftell (f);
    fseek (f, 0, SEEK_SET);
    char *in = malloc ((size_t) n);
    if (!in || fread (in, 1, (size_t) n, f) != (size_t) n)
        return 2;
    fclose (f);

    bz_stream s = {};
    const int r = BZ2_bzDecompressInit (&s, 0, 0);
    if (r != BZ_OK) {
        fprintf (stderr, "BZ2_bzDecompressInit: %d\n", r);
        return 1;
    }
    s.next_in = in;
    s.avail_in = (unsigned int) n;
    long total = 0;
    char out[65536];
    for (;;) {
        s.next_out = out;
        s.avail_out = sizeof out;
        const int ret = BZ2_bzDecompress (&s);
        total += (long) (sizeof out - s.avail_out);
        if (ret == BZ_STREAM_END)
            break;
        if (ret != BZ_OK) {
            fprintf (stderr, "BZ2_bzDecompress: %d\n", ret);
            return 1;
        }
        if (s.avail_in == 0) {
            fprintf (stderr, "truncated input\n");
            return 1;
        }
    }
    BZ2_bzDecompressEnd (&s);
    fprintf (stdout, "ok %ld bytes\n", total);
    return 0;
}