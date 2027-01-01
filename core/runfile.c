/* The .run files: see machine.h */
#include "machine.h"
#include <string.h>

int hc_runtext(const uint8_t *data, uint32_t size, const char *key, char *out, int n)
{
    const char *p = (const char *)data, *const end = p + size;
    const size_t k = strlen(key);
    while (p < end)
    {
        const char *e = memchr(p, '\n', end - p);
        if (!e)
            e = end;
        if ((size_t)(e - p) > k && !memcmp(p, key, k) && p[k] == '=')
        {
            int i = 0;
            for (p += k + 1; p < e && *p != '\r' && i < n - 1; p++)
                out[i++] = *p;
            out[i] = 0;
            return i;
        }
        p = e + 1;
    }
    return 0;
}
