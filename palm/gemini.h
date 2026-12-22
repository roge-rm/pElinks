#ifndef PELINKS_PALM_GEMINI_H
#define PELINKS_PALM_GEMINI_H

#include <PalmOS.h>

Boolean palm_gemini_status(Char *line, UInt16 length, UInt16 *status, Char **meta);
Char *palm_gemtext_to_html(const Char *text, UInt16 length, UInt16 capacity, UInt16 *out_len);

#ifdef PALM_OS5
/* The expiry follows the fingerprint. Asks before replacing or dropping a saved certificate. */
const Char *palm_gemini_authenticate(const Char *host, UInt16 port, const UInt8 *fingerprint);
Boolean palm_gemini_forget_pins(void);
#endif

#endif
