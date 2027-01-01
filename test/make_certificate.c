// Writes a certificate as the board makes it: make_certificate KEYFILE CERTFILE
#include "certificate.h"

#include <stdio.h>
#include <sys/random.h>

static int random_bytes(void *ctx, unsigned char *out, size_t size)
{
    (void)ctx;
    return getrandom(out, size, 0) == (ssize_t)size ? 0 : -1;
}

static int save(const char *path, const void *data, size_t size)
{
    FILE *f = fopen(path, "wb");
    int ok = f && fwrite(data, 1, size, f) == size;
    return f && !fclose(f) && ok;
}

int main(int argc, char **argv)
{
    certificate_t c;
    if (argc != 3 || !certificate_make(&c, random_bytes)) return 1;
    return !(save(argv[1], c.key, c.key_length) && save(argv[2], c.certificate, c.certificate_length));
}
