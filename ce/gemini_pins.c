#include <stdlib.h>
#include <string.h>

#include "compat/stdlib_extra.h"
#include "browser_state.h"
#include "gemini_pins.h"

/* Entries are saved as they are here, oldest first. */
struct gemini_pin {
	char host[254];
	unsigned short port;
	unsigned long expiry;
	unsigned char fingerprint[32];
};

struct gemini_pins {
	unsigned int count;
	struct gemini_pin entries[CE_PIN_LIMIT];
};

static struct ce_pin_offer offer;
static struct gemini_pin offered;

static struct gemini_pins *load_pins(enum ce_pin_status *status)
{
	struct gemini_pins *pins = calloc(1, sizeof(*pins));
	unsigned int index;

	if (!pins) {
		*status = CE_PIN_NO_MEMORY;
		return NULL;
	}
	*status = CE_PIN_STORE_FAILED;
	if (!ce_state_read(CE_STATE_GEMINI, pins, sizeof(*pins)) && ce_state_exists(CE_STATE_GEMINI)) {
		if (ce_state_damaged(CE_STATE_GEMINI, sizeof(*pins)))
			*status = CE_PIN_DAMAGED;
		goto failed;
	}
	if (pins->count > CE_PIN_LIMIT)
		goto failed;
	for (index = 0; index < pins->count; ++index)
		if (!memchr(pins->entries[index].host, 0, sizeof(pins->entries[index].host)))
			goto failed;
	*status = CE_PIN_OK;
	return pins;

failed:
	free(pins);
	return NULL;
}

static struct gemini_pin *find_pin(struct gemini_pins *pins, const char *host, unsigned short port)
{
	unsigned int index;

	for (index = 0; index < pins->count; ++index) {
		struct gemini_pin *pin = &pins->entries[index];

		if (pin->port == port && !strcmp(pin->host, host))
			return pin;
	}
	return NULL;
}

static void remove_pin(struct gemini_pins *pins, struct gemini_pin *pin)
{
	unsigned int index = pin - pins->entries;

	--pins->count;
	memmove(pin, pin + 1, (pins->count - index) * sizeof(*pin));
	memset(&pins->entries[pins->count], 0, sizeof(*pin));
}

static void make_offer(enum ce_pin_status reason, const struct gemini_pin *old, unsigned long date)
{
	offer.reason = reason;
	strcpy(offer.host, offered.host);
	offer.port = offered.port;
	if (old) {
		strcpy(offer.old_host, old->host);
		offer.old_port = old->port;
		offer.old_expired = date > old->expiry;
	} else {
		offer.all_lost = ce_state_damaged(CE_STATE_GEMINI, sizeof(struct gemini_pins)) == CE_STATE_LOST;
	}
}

enum ce_pin_status ce_pin_check(const char *host, unsigned short port, unsigned long date,
				unsigned long expiry, const unsigned char fingerprint[32])
{
	enum ce_pin_status status;
	struct gemini_pins *pins;
	struct gemini_pin *pin;

	ce_pin_decline();
	if (strlen(host) >= sizeof(offered.host))
		return CE_PIN_STORE_FAILED;
	strcpy(offered.host, host);
	offered.port = port;
	offered.expiry = expiry;
	memcpy(offered.fingerprint, fingerprint, sizeof(offered.fingerprint));
	pins = load_pins(&status);
	if (!pins) {
		if (status == CE_PIN_DAMAGED)
			make_offer(status, NULL, date);
		return status;
	}
	pin = find_pin(pins, host, port);
	if (pin) {
		if (memcmp(pin->fingerprint, fingerprint, sizeof(pin->fingerprint)))
			status = CE_PIN_CHANGED;
		else if (date > pin->expiry)
			status = CE_PIN_EXPIRED;
	} else if (pins->count == CE_PIN_LIMIT) {
		pin = pins->entries;
		status = CE_PIN_FULL;
	} else {
		pins->entries[pins->count++] = offered;
		if (!ce_state_write(CE_STATE_GEMINI, pins, sizeof(*pins)))
			status = CE_PIN_STORE_FAILED;
	}
	if (status == CE_PIN_CHANGED || status == CE_PIN_FULL)
		make_offer(status, pin, date);
	free(pins);
	return status;
}

const struct ce_pin_offer *ce_pin_offered(void)
{
	return offer.reason == CE_PIN_OK ? NULL : &offer;
}

int ce_pin_accept(void)
{
	enum ce_pin_status status;
	struct gemini_pins *pins;
	struct gemini_pin *old;
	int success = 0;

	if (offer.reason == CE_PIN_OK)
		return 0;
	if (offer.reason == CE_PIN_DAMAGED) {
		ce_pin_decline();
		return ce_state_recover(CE_STATE_GEMINI, sizeof(*pins));
	}
	pins = load_pins(&status);
	if (pins) {
		old = find_pin(pins, offer.old_host, offer.old_port);
		if (old)
			remove_pin(pins, old);
		if (pins->count < CE_PIN_LIMIT && !find_pin(pins, offered.host, offered.port)) {
			pins->entries[pins->count++] = offered;
			success = ce_state_write(CE_STATE_GEMINI, pins, sizeof(*pins));
		}
		free(pins);
	}
	ce_pin_decline();
	return success;
}

void ce_pin_decline(void)
{
	memset(&offer, 0, sizeof(offer));
	memset(&offered, 0, sizeof(offered));
}

int ce_gemini_clear_pins(void)
{
	return ce_state_clear(CE_STATE_GEMINI);
}
