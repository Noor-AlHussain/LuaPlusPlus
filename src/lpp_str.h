/* lpp_str.h -- bounded string copy for the fixed-size name buffers.
**
** The older call sites used strncpy(dst, src, cap - 1) and relied on dst
** having been zeroed by calloc to end up NUL-terminated. The two functions
** below end dst with a NUL themselves, so that assumption is gone, and so
** are the -Wstringop-truncation warnings that came with it. */
#ifndef LPP_STR_H
#define LPP_STR_H

#include <stddef.h>
#include <string.h>

/* lpp_copy(dst, cap, src): copy at most cap-1 bytes of src into dst,
** zero-fill the rest of dst's first cap bytes, and always leave dst
** NUL-terminated. Does nothing when cap is 0. */
static inline void lpp_copy(char *dst, size_t cap, const char *src) {
    if (cap == 0) return;
    size_t n = 0;
    while (n + 1 < cap && src[n]) n++;
    memcpy(dst, src, n);
    memset(dst + n, 0, cap - n);
}

/* lpp_append(dst, cap, src): append as many bytes of src to the string in
** dst as fit in dst's cap bytes, and always leave dst NUL-terminated.
** Does nothing when cap is 0 or dst is already full. This is
** strncat(dst, src, cap - strlen(dst) - 1), written so that the compiler
** can see that the bound makes it safe. */
static inline void lpp_append(char *dst, size_t cap, const char *src) {
    size_t len = strlen(dst);
    if (cap == 0 || len + 1 >= cap) return;
    size_t room = cap - len - 1, n = 0;
    while (n < room && src[n]) n++;
    memcpy(dst + len, src, n);
    dst[len + n] = '\0';
}

#endif /* LPP_STR_H */
