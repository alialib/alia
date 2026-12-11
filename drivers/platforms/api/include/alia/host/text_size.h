#ifndef ALIA_HOST_TEXT_SIZE_H
#define ALIA_HOST_TEXT_SIZE_H

#include <alia/abi/prelude.h>

ALIA_EXTERN_C_BEGIN

// A platform host may report a preferred size for body text, in pixels at 96
// DPI (i.e., CSS pixels). On the web, it comes from the page that embeds the
// app (see `alia_web_dom_host`). A size of 0 means that there's no
// preference.

// Invoked by a platform host when its preferred text size changes. This is
// called between passes.
typedef void (*alia_host_text_size_fn)(void* user_data, float size);

typedef struct alia_host_text_size_handler
{
    alia_host_text_size_fn fn;
    void* user_data;
} alia_host_text_size_handler;

ALIA_EXTERN_C_END

#endif /* ALIA_HOST_TEXT_SIZE_H */
