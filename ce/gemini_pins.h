#ifndef PELINKS_CE_GEMINI_PINS_H
#define PELINKS_CE_GEMINI_PINS_H

#define CE_PIN_LIMIT 32

enum ce_pin_status {
	CE_PIN_OK,
	CE_PIN_CHANGED,
	CE_PIN_FULL,
	CE_PIN_DAMAGED,
	CE_PIN_EXPIRED,
	CE_PIN_STORE_FAILED,
	CE_PIN_NO_MEMORY
};

/* What the user has to agree to before the last checked server is trusted. */
struct ce_pin_offer {
	enum ce_pin_status reason;
	char host[254];
	unsigned short port;
	/* The pin to drop when full, or the one that changed. */
	char old_host[254];
	unsigned short old_port;
	int old_expired;
	/* No readable copy is left. */
	int all_lost;
};

/* Times are in seconds since 1970. Saves the first certificate from each host and port. */
enum ce_pin_status ce_pin_check(const char *host, unsigned short port, unsigned long date,
				unsigned long expiry, const unsigned char fingerprint[32]);
/* Returns NULL when nothing is waiting for an answer. */
const struct ce_pin_offer *ce_pin_offered(void);
/* Applies the offer. The connection then has to be made and checked again. */
int ce_pin_accept(void);
void ce_pin_decline(void);
int ce_gemini_clear_pins(void);

#endif
