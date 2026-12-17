#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "mbedtls/ctr_drbg.h"
#include "mbedtls/platform_util.h"
#include "mbedtls/sha256.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"
#include "psa/crypto.h"

#include "browser_state.h"
#include "tls.h"
#include "tls_platform.h"

#define CE_TLS_MEMORY_LIMIT (192UL * 1024)
#define CE_TLS_SESSION_MAX 4096
#define CE_TLS_CERT_MAX 8192
#define CE_TLS_SESSION_LIFE (15UL * 60)
#define CE_TLS_KEY_LENGTH 8
#define CE_TLS_BUNDLE_MAGIC "PLCA0002"
#define CE_GEMINI_PIN_LIMIT 32

enum tls_error {
	TLS_BAD_CLOCK = -100001,
	TLS_BAD_SEED = -100002,
	TLS_SEED_WRITE_FAILED = -100003,
	TLS_BAD_BUNDLE = -100004,
	TLS_NO_MEMORY = -100005,
	TLS_IO_FAILED = -100006,
	TLS_PEER_HOST = -100007,
	TLS_PEER_DATE = -100008,
	TLS_PEER_CHAIN = -100009,
	TLS_PEER_TRUNCATED = -100010,
	TLS_UNAVAILABLE = -100011,
	TLS_GEMINI_CHANGED = -100012,
	TLS_GEMINI_PIN_STORE = -100013,
	TLS_GEMINI_PIN_LIMIT = -100014
};

struct tls_connection {
	ce_socket socket;
	char host[254];
	unsigned short port;
	int gemini;
	unsigned char seed[CE_TLS_SEED_SIZE];
	int used_seed;
	int bundle_error;
	int checked_certificate;
	unsigned long chain_expiry;
	unsigned long authenticated_at;
	unsigned long authenticated_tick;
	unsigned long certificate_expiry;
	mbedtls_ssl_context ssl;
	mbedtls_ssl_config config;
	mbedtls_ctr_drbg_context rng;
};

static struct tls_connection *active;
static size_t allocation_total;
static void *bundle;
static unsigned long bundle_size;

static struct {
	unsigned char data[CE_TLS_SESSION_MAX];
	size_t length;
	char host[254];
	unsigned short port;
	unsigned long authenticated_at;
	unsigned long authenticated_tick;
	unsigned long certificate_expiry;
} saved;

struct gemini_pin {
	char host[254];
	unsigned short port;
	unsigned long expiry;
	unsigned char fingerprint[32];
};

struct gemini_pins {
	unsigned int count;
	struct gemini_pin entries[CE_GEMINI_PIN_LIMIT];
};

union allocation_header {
	size_t length;
	uint64_t alignment;
};

void *ce_tls_calloc(size_t count, size_t size)
{
	union allocation_header *header;
	size_t length;

	if (!size || !count ||
	    count > (CE_TLS_MEMORY_LIMIT - allocation_total) / size)
		return NULL;
	length = count * size + sizeof(*header);
	if (length > CE_TLS_MEMORY_LIMIT - allocation_total)
		return NULL;
	header = calloc(1, length);
	if (!header)
		return NULL;
	header->length = length;
	allocation_total += length;
	return header + 1;
}

void ce_tls_free(void *memory)
{
	union allocation_header *header;

	if (!memory)
		return;
	header = (union allocation_header *)memory - 1;
	allocation_total -= header->length;
	free(header);
}

static int leap_year(unsigned int year)
{
	return !(year % 4) && (year % 100 || !(year % 400));
}

struct tm *mbedtls_platform_gmtime_r(const mbedtls_time_t *time, struct tm *out)
{
	static const unsigned char month_days[] = {31, 28, 31, 30, 31, 30,
						     31, 31, 30, 31, 30, 31};
	unsigned long days = *time / 86400UL;
	unsigned long rest = *time % 86400UL;
	unsigned int year = 1970;
	int month;

	memset(out, 0, sizeof(*out));
	out->tm_wday = (days + 4) % 7;
	out->tm_hour = rest / 3600;
	out->tm_min = (rest % 3600) / 60;
	out->tm_sec = rest % 60;
	while (days >= 365UL + leap_year(year))
		days -= 365UL + leap_year(year++);
	out->tm_year = year - 1900;
	out->tm_yday = days;
	for (month = 0; month < 11; ++month) {
		unsigned int length = month_days[month] + (month == 1 && leap_year(year));

		if (days < length)
			break;
		days -= length;
	}
	out->tm_mon = month;
	out->tm_mday = days + 1;
	return out;
}

mbedtls_ms_time_t mbedtls_ms_time(void)
{
	return (mbedtls_ms_time_t)ce_tls_time(NULL) * 1000;
}

static int seed_once(void *context, unsigned char *data, size_t length)
{
	struct tls_connection *connection = context;

	if (connection->used_seed || length != sizeof(connection->seed))
		return -1;
	memcpy(data, connection->seed, length);
	connection->used_seed = 1;
	return 0;
}

static int init_random(struct tls_connection *connection)
{
	void *file = ce_tls_open_seed(connection->seed);
	unsigned char replacement[CE_TLS_SEED_SIZE];
	static const unsigned char personalization[] = "pElinks CE TLS";
	int status = TLS_BAD_SEED;
	unsigned int different = 0;
	unsigned int index;

	if (!file)
		goto out;
	for (index = 1; index < sizeof(connection->seed); ++index)
		different |= connection->seed[0] ^ connection->seed[index];
	if (!different)
		goto out;

	mbedtls_ctr_drbg_set_entropy_len(&connection->rng, sizeof(connection->seed));
	if (mbedtls_ctr_drbg_seed(&connection->rng, seed_once, connection,
				  personalization, sizeof(personalization)) != 0 ||
	    mbedtls_ctr_drbg_random(&connection->rng, replacement, sizeof(replacement)) != 0)
		goto out;
	status = ce_tls_replace_seed(file, replacement) ? 0 : TLS_SEED_WRITE_FAILED;

out:
	if (file)
		ce_tls_close_file(file);
	mbedtls_platform_zeroize(connection->seed, sizeof(connection->seed));
	mbedtls_platform_zeroize(replacement, sizeof(replacement));
	return status;
}

psa_status_t mbedtls_psa_external_get_random(mbedtls_psa_external_random_context_t *context,
					    uint8_t *output, size_t size, size_t *length)
{
	(void)context;
	*length = 0;
	if (!active || mbedtls_ctr_drbg_random(&active->rng, output, size) != 0)
		return PSA_ERROR_INSUFFICIENT_ENTROPY;
	*length = size;
	return PSA_SUCCESS;
}

static int open_bundle(void)
{
	void *file;
	char signature[sizeof(CE_TLS_BUNDLE_MAGIC) - 1];
	unsigned long size;

	if (bundle)
		return 1;
	file = ce_tls_open_bundle();
	if (!file)
		return 0;
	size = ce_tls_file_size(file);
	if (size <= sizeof(signature) || size > CE_TLS_BUNDLE_SIZE_MAX ||
	    !ce_tls_read_file(file, signature, sizeof(signature)) ||
	    memcmp(signature, CE_TLS_BUNDLE_MAGIC, sizeof(signature)) != 0) {
		ce_tls_close_file(file);
		return 0;
	}
	bundle_size = size;
	bundle = file;
	return 1;
}

static int name_hash_part(mbedtls_sha256_context *sha, const mbedtls_x509_buf *part,
			  int is_value)
{
	unsigned char prefix[5];
	unsigned char folded[64];
	int fold = is_value && (part->tag == MBEDTLS_ASN1_UTF8_STRING ||
			        part->tag == MBEDTLS_ASN1_PRINTABLE_STRING);
	const unsigned char *data = part->p;
	size_t remaining = part->len;
	int status;

	prefix[0] = (unsigned char)(fold ? MBEDTLS_ASN1_UTF8_STRING : part->tag);
	prefix[1] = (unsigned char)(part->len >> 24);
	prefix[2] = (unsigned char)(part->len >> 16);
	prefix[3] = (unsigned char)(part->len >> 8);
	prefix[4] = (unsigned char)part->len;
	status = mbedtls_sha256_update(sha, prefix, sizeof(prefix));
	if (status || !fold)
		return status ? status : mbedtls_sha256_update(sha, data, remaining);

	while (remaining) {
		size_t count = remaining < sizeof(folded) ? remaining : sizeof(folded);
		size_t index;

		for (index = 0; index < count; ++index) {
			unsigned char byte = data[index];

			folded[index] = (byte >= 'A' && byte <= 'Z') ? byte + ('a' - 'A') : byte;
		}
		status = mbedtls_sha256_update(sha, folded, count);
		if (status)
			break;
		data += count;
		remaining -= count;
	}
	return status;
}

/* Match the CA index's subset of name normalisation. Mbed TLS verifies
 * the actual issuer and key against all candidates returned by this index. */
static int issuer_key(const mbedtls_x509_name *name, unsigned char key[32])
{
	mbedtls_sha256_context sha;
	int status;

	mbedtls_sha256_init(&sha);
	status = mbedtls_sha256_starts(&sha, 0);
	while (!status && name && name->oid.p) {
		unsigned char merged = name->MBEDTLS_PRIVATE(next_merged) != 0;

		status = name_hash_part(&sha, &name->oid, 0);
		if (!status)
			status = name_hash_part(&sha, &name->val, 1);
		if (!status)
			status = mbedtls_sha256_update(&sha, &merged, 1);
		name = name->next;
	}
	if (!status)
		status = mbedtls_sha256_finish(&sha, key);
	mbedtls_sha256_free(&sha);
	return status;
}

static int lookup_ca(void *context, const mbedtls_x509_crt *child,
		     mbedtls_x509_crt **candidates)
{
	struct tls_connection *connection = context;
	unsigned long left = bundle_size - (sizeof(CE_TLS_BUNDLE_MAGIC) - 1);
	unsigned char key[32];
	unsigned char record[CE_TLS_KEY_LENGTH + 2];
	unsigned char *der = NULL;
	mbedtls_x509_crt *list = NULL;
	int result = MBEDTLS_ERR_X509_FILE_IO_ERROR;

	*candidates = NULL;
	if (issuer_key(&child->issuer, key) != 0 ||
	    !ce_tls_rewind_bundle(bundle, sizeof(CE_TLS_BUNDLE_MAGIC) - 1))
		goto failed;
	while (left) {
		unsigned int length;
		mbedtls_x509_crt *parsed;

		if (left < sizeof(record) || !ce_tls_read_file(bundle, record, sizeof(record)))
			goto failed;
		left -= sizeof(record);
		length = ((unsigned int)record[CE_TLS_KEY_LENGTH] << 8) |
			 record[CE_TLS_KEY_LENGTH + 1];
		if (!length || length > CE_TLS_CERT_MAX || length > left)
			goto failed;
		left -= length;
		if (memcmp(record, key, CE_TLS_KEY_LENGTH) != 0) {
			if (!ce_tls_skip_file(bundle, length))
				goto failed;
			continue;
		}
		der = ce_tls_calloc(1, length);
		parsed = ce_tls_calloc(1, sizeof(*parsed));
		if (!der || !parsed) {
			ce_tls_free(parsed);
			result = MBEDTLS_ERR_X509_ALLOC_FAILED;
			goto failed;
		}
		mbedtls_x509_crt_init(parsed);
		if (ce_tls_read_file(bundle, der, length)) {
			int parse_error = mbedtls_x509_crt_parse_der(parsed, der, length);

			/* Unsupported anchors can coexist with supported ones. */
			if (!parse_error) {
				parsed->next = list;
				list = parsed;
				parsed = NULL;
			}
		} else {
			ce_tls_free(parsed);
			goto failed;
		}
		if (parsed) {
			mbedtls_x509_crt_free(parsed);
			ce_tls_free(parsed);
		}
		ce_tls_free(der);
		der = NULL;
	}
	*candidates = list;
	return 0;

failed:
	connection->bundle_error = result == MBEDTLS_ERR_X509_ALLOC_FAILED ? TLS_NO_MEMORY : TLS_BAD_BUNDLE;
	ce_tls_free(der);
	if (list) {
		mbedtls_x509_crt_free(list);
		ce_tls_free(list);
	}
	return result;
}

static int bio_send(void *context, const unsigned char *data, size_t length)
{
	struct tls_connection *connection = context;
	int error;
	int result = ce_net_write(connection->socket, data, (int)length, &error);

	if (result > 0)
		return result;
	return result < 0 && ce_net_would_block(error) ? MBEDTLS_ERR_SSL_WANT_WRITE : TLS_IO_FAILED;
}

static int bio_receive(void *context, unsigned char *data, size_t length)
{
	struct tls_connection *connection = context;
	int error;
	int result = ce_net_read(connection->socket, data, (int)length, &error);

	if (result > 0)
		return result;
	if (!result)
		return MBEDTLS_ERR_SSL_CONN_EOF;
	return ce_net_would_block(error) ? MBEDTLS_ERR_SSL_WANT_READ : TLS_IO_FAILED;
}

static int record_verified_date(void *context, mbedtls_x509_crt *cert, int depth,
				uint32_t *flags)
{
	struct tls_connection *connection = context;
	const mbedtls_x509_time *date = &cert->valid_to;
	unsigned long expiry = ce_tls_epoch(date->year, date->mon, date->day,
					    date->hour, date->min, date->sec);

	(void)flags;
	if (!depth)
		connection->checked_certificate = 1;
	if (expiry < connection->chain_expiry)
		connection->chain_expiry = expiry;
	return 0;
}

static int authentication_current(unsigned long time, unsigned long authenticated_at,
				  unsigned long authenticated_tick, unsigned long certificate_expiry)
{
	return authenticated_at && time >= authenticated_at &&
	       time - authenticated_at <= CE_TLS_SESSION_LIFE && time <= certificate_expiry &&
	       ce_tls_ticks() - authenticated_tick <= CE_TLS_SESSION_LIFE * 1000UL;
}

static void save_session(struct tls_connection *connection)
{
	mbedtls_ssl_session session;

	if (!authentication_current(ce_tls_time(NULL), connection->authenticated_at,
				    connection->authenticated_tick, connection->certificate_expiry))
		return;
	mbedtls_ssl_session_init(&session);
	if (!mbedtls_ssl_get_session(&connection->ssl, &session)) {
		size_t length;
		if (!mbedtls_ssl_session_save(&session, saved.data, sizeof(saved.data), &length)) {
			saved.length = length;
			strcpy(saved.host, connection->host);
			saved.port = connection->port;
			saved.authenticated_at = connection->authenticated_at;
			saved.authenticated_tick = connection->authenticated_tick;
			saved.certificate_expiry = connection->certificate_expiry;
		} else {
			saved.length = 0;
		}
	}
	mbedtls_ssl_session_free(&session);
}

static void resume_session(struct tls_connection *connection, unsigned long time)
{
	mbedtls_ssl_session session;

	if (!saved.length || strcmp(saved.host, connection->host) || saved.port != connection->port)
		return;
	mbedtls_ssl_session_init(&session);
	if (authentication_current(time, saved.authenticated_at, saved.authenticated_tick,
				   saved.certificate_expiry) &&
	    !mbedtls_ssl_session_load(&session, saved.data, saved.length) &&
	    !mbedtls_ssl_set_session(&connection->ssl, &session)) {
		connection->authenticated_at = saved.authenticated_at;
		connection->authenticated_tick = saved.authenticated_tick;
		connection->certificate_expiry = saved.certificate_expiry;
	}
	mbedtls_ssl_session_free(&session);
	/* Offer each ticket at most once. */
	mbedtls_platform_zeroize(&saved, sizeof(saved));
}

static void close_tls(void *context)
{
	struct tls_connection *connection = context;

	mbedtls_ssl_free(&connection->ssl);
	mbedtls_ssl_config_free(&connection->config);
	mbedtls_psa_crypto_free();
	mbedtls_ctr_drbg_free(&connection->rng);
	free(connection);
	active = NULL;
}

static int store_gemini_pin(const char *host, unsigned short port,
			    unsigned long date, unsigned long expiry, const unsigned char *fingerprint)
{
	struct gemini_pins *pins;
	struct gemini_pin *pin;
	unsigned int index;
	int status = TLS_GEMINI_PIN_STORE;

	pins = calloc(1, sizeof(*pins));
	if (!pins)
		return TLS_NO_MEMORY;
	if (!ce_state_read(CE_STATE_GEMINI, pins, sizeof(*pins)) && ce_state_exists(CE_STATE_GEMINI))
		goto done;
	if (pins->count > CE_GEMINI_PIN_LIMIT)
		goto done;
	for (index = 0; index < pins->count; ++index) {
		pin = &pins->entries[index];
		if (!memchr(pin->host, 0, sizeof(pin->host)))
			goto done;
		if (pin->port == port && !strcmp(pin->host, host)) {
			status = memcmp(pin->fingerprint, fingerprint, sizeof(pin->fingerprint)) ?
				TLS_GEMINI_CHANGED : date > pin->expiry ? TLS_PEER_DATE : 0;
			goto done;
		}
	}
	if (pins->count == CE_GEMINI_PIN_LIMIT) {
		status = TLS_GEMINI_PIN_LIMIT;
		goto done;
	}
	pin = &pins->entries[pins->count++];
	strcpy(pin->host, host);
	pin->port = port;
	pin->expiry = expiry;
	memcpy(pin->fingerprint, fingerprint, sizeof(pin->fingerprint));
	if (ce_state_write(CE_STATE_GEMINI, pins, sizeof(*pins)))
		status = 0;

done:
	free(pins);
	return status;
}

int ce_gemini_clear_pins(void)
{
	return ce_state_clear(CE_STATE_GEMINI);
}

static int authenticate_gemini(struct tls_connection *connection)
{
	const mbedtls_x509_crt *peer = mbedtls_ssl_get_peer_cert(&connection->ssl);
	uint32_t flags = mbedtls_ssl_get_verify_result(&connection->ssl);
	unsigned long date = ce_tls_time(NULL);
	unsigned long expiry;
	unsigned char fingerprint[32];

	if (!date)
		return TLS_BAD_CLOCK;
	if (!peer || flags == (uint32_t)-1)
		return TLS_PEER_CHAIN;
	if (flags & MBEDTLS_X509_BADCERT_CN_MISMATCH)
		return TLS_PEER_HOST;
	if (flags & (MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE))
		return TLS_PEER_DATE;
	if (flags & ~MBEDTLS_X509_BADCERT_NOT_TRUSTED)
		return TLS_PEER_CHAIN;
	expiry = ce_tls_epoch(peer->valid_to.year, peer->valid_to.mon, peer->valid_to.day,
			      peer->valid_to.hour, peer->valid_to.min, peer->valid_to.sec);
	if (date > expiry)
		return TLS_PEER_DATE;
	if (mbedtls_sha256(peer->raw.p, peer->raw.len, fingerprint, 0))
		return TLS_PEER_CHAIN;
	return store_gemini_pin(connection->host, connection->port, date, expiry, fingerprint);
}

static void *open_tls_connection(ce_socket socket, const char *host, unsigned short port,
				 int gemini, int *error)
{
	struct tls_connection *connection;
	unsigned long date = ce_tls_time(NULL);
	int status;

	if (active || !host || !*host || strlen(host) >= sizeof(connection->host)) {
		*error = TLS_UNAVAILABLE;
		return NULL;
	}
	if (!date) {
		*error = TLS_BAD_CLOCK;
		return NULL;
	}
	if (!gemini && !open_bundle()) {
		*error = TLS_BAD_BUNDLE;
		return NULL;
	}

	connection = calloc(1, sizeof(*connection));
	if (!connection) {
		*error = TLS_NO_MEMORY;
		return NULL;
	}
	active = connection;
	connection->socket = socket;
	connection->port = port;
	connection->gemini = gemini;
	connection->chain_expiry = ~0UL;
	strcpy(connection->host, host);
	if (gemini) {
		char *letter;

		for (letter = connection->host; *letter; ++letter)
			if (*letter >= 'A' && *letter <= 'Z')
				*letter += 'a' - 'A';
	}
	mbedtls_ssl_init(&connection->ssl);
	mbedtls_ssl_config_init(&connection->config);
	mbedtls_ctr_drbg_init(&connection->rng);

	status = init_random(connection);
	if (status)
		goto failed;
	if (psa_crypto_init() != PSA_SUCCESS) {
		status = TLS_UNAVAILABLE;
		goto failed;
	}
	status = mbedtls_ssl_config_defaults(&connection->config, MBEDTLS_SSL_IS_CLIENT,
					     MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
	if (status)
		goto failed;
	mbedtls_ssl_conf_min_tls_version(&connection->config, MBEDTLS_SSL_VERSION_TLS1_2);
	mbedtls_ssl_conf_rng(&connection->config, mbedtls_ctr_drbg_random, &connection->rng);
	if (gemini) {
		/* The post-handshake check requires the server's saved fingerprint. */
		mbedtls_ssl_conf_authmode(&connection->config, MBEDTLS_SSL_VERIFY_OPTIONAL);
		mbedtls_ssl_conf_session_tickets(&connection->config, MBEDTLS_SSL_SESSION_TICKETS_DISABLED);
	} else {
		mbedtls_ssl_conf_authmode(&connection->config, MBEDTLS_SSL_VERIFY_REQUIRED);
		mbedtls_ssl_conf_ca_cb(&connection->config, lookup_ca, connection);
		mbedtls_ssl_conf_verify(&connection->config, record_verified_date, connection);
		mbedtls_ssl_conf_session_tickets(&connection->config, MBEDTLS_SSL_SESSION_TICKETS_ENABLED);
		mbedtls_ssl_conf_tls13_enable_signal_new_session_tickets(
			&connection->config, MBEDTLS_SSL_TLS1_3_SIGNAL_NEW_SESSION_TICKETS_ENABLED);
	}
	status = mbedtls_ssl_setup(&connection->ssl, &connection->config);
	if (!status)
		status = mbedtls_ssl_set_hostname(&connection->ssl,
			gemini && !host[strspn(host, "0123456789.")] ? NULL : host);
	if (status)
		goto failed;
	mbedtls_ssl_set_bio(&connection->ssl, connection, bio_send, bio_receive, NULL);
	if (!gemini)
		resume_session(connection, date);
	return connection;

failed:
	close_tls(connection);
	*error = status;
	return NULL;
}

static void *open_tls(ce_socket socket, const char *host, unsigned short port, int *error)
{
	return open_tls_connection(socket, host, port, 0, error);
}

static void *open_gemini_tls(ce_socket socket, const char *host, unsigned short port, int *error)
{
	return open_tls_connection(socket, host, port, 1, error);
}

static int want_io(int status)
{
	return status == MBEDTLS_ERR_SSL_WANT_READ || status == MBEDTLS_ERR_SSL_WANT_WRITE ||
	       status == MBEDTLS_ERR_SSL_CRYPTO_IN_PROGRESS;
}

static int verification_error(struct tls_connection *connection, int status)
{
	uint32_t flags = mbedtls_ssl_get_verify_result(&connection->ssl);

	if (connection->bundle_error)
		return connection->bundle_error;
	if (flags != (uint32_t)-1 && flags != 0) {
		if (flags & MBEDTLS_X509_BADCERT_CN_MISMATCH)
			return TLS_PEER_HOST;
		if (flags & (MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE))
			return TLS_PEER_DATE;
		return TLS_PEER_CHAIN;
	}
	return status;
}

static enum ce_net_state handshake(void *context, int *error)
{
	struct tls_connection *connection = context;
	int status = mbedtls_ssl_handshake(&connection->ssl);

	if (!status && connection->gemini) {
		*error = authenticate_gemini(connection);
		return *error ? CE_NET_FAILED : CE_NET_READY;
	}
	if (!status) {
		unsigned long date = ce_tls_time(NULL);

		if (connection->checked_certificate) {
			connection->authenticated_at = date;
			connection->authenticated_tick = ce_tls_ticks();
			connection->certificate_expiry = connection->chain_expiry;
		}
		if (!date || !authentication_current(date, connection->authenticated_at,
						     connection->authenticated_tick,
						     connection->certificate_expiry)) {
			*error = date ? TLS_PEER_DATE : TLS_BAD_CLOCK;
			return CE_NET_FAILED;
		}
		if (mbedtls_ssl_get_version_number(&connection->ssl) == MBEDTLS_SSL_VERSION_TLS1_2)
			save_session(connection);
		return CE_NET_READY;
	}
	if (status == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) {
		if (!connection->gemini)
			save_session(connection);
		return CE_NET_PENDING;
	}
	if (want_io(status))
		return CE_NET_PENDING;
	*error = verification_error(connection, status);
	return CE_NET_FAILED;
}

static int read_tls(void *context, void *data, int length, int *error)
{
	struct tls_connection *connection = context;
	int status = mbedtls_ssl_read(&connection->ssl, data, length);

	if (status > 0)
		return status;
	if (status == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY)
		return 0;
	if (status == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) {
		if (!connection->gemini)
			save_session(connection);
		return CE_HTTP_AGAIN;
	}
	if (want_io(status))
		return CE_HTTP_AGAIN;
	*error = status == MBEDTLS_ERR_SSL_CONN_EOF || !status ? TLS_PEER_TRUNCATED : status;
	return -1;
}

static int write_tls(void *context, const void *data, int length, int *error)
{
	struct tls_connection *connection = context;
	int status = mbedtls_ssl_write(&connection->ssl, data, length);

	if (status > 0)
		return status;
	if (want_io(status))
		return CE_HTTP_AGAIN;
	*error = status;
	return -1;
}

const struct ce_http_tls ce_http_tls_backend = {
	open_tls,
	handshake,
	read_tls,
	write_tls,
	close_tls
};

const struct ce_http_tls ce_gemini_tls_backend = {
	open_gemini_tls,
	handshake,
	read_tls,
	write_tls,
	close_tls
};

void ce_tls_shutdown(void)
{
	if (bundle) {
		ce_tls_close_file(bundle);
		bundle = NULL;
	}
	mbedtls_platform_zeroize(&saved, sizeof(saved));
}

const char *ce_tls_error_text(int error)
{
	switch (error) {
	case TLS_BAD_CLOCK: return "Set the device's date and time for HTTPS";
	case TLS_BAD_SEED: return "HTTPS needs a private pElinks.seed file";
	case TLS_SEED_WRITE_FAILED: return "Could not update pElinks.seed";
	case TLS_BAD_BUNDLE: return "Could not read the HTTPS trust file pElinks.ca";
	case TLS_NO_MEMORY:
	case MBEDTLS_ERR_SSL_ALLOC_FAILED: return "Not enough memory for HTTPS";
	case TLS_IO_FAILED: return "The HTTPS connection failed";
	case TLS_PEER_HOST: return "The certificate is for a different website";
	case TLS_PEER_DATE: return "Certificate date invalid. Check the device clock";
	case TLS_PEER_CHAIN: return "The website's certificate is untrusted";
	case TLS_PEER_TRUNCATED: return "The HTTPS connection closed early";
	default: return "Could not secure the HTTPS connection";
	}
}

const char *ce_gemini_tls_error_text(int error)
{
	switch (error) {
	case TLS_BAD_CLOCK: return "Set the device's date and time for Gemini";
	case TLS_BAD_SEED: return "Gemini needs a private pElinks.seed file";
	case TLS_SEED_WRITE_FAILED: return "Could not update pElinks.seed";
	case TLS_NO_MEMORY:
	case MBEDTLS_ERR_SSL_ALLOC_FAILED: return "Not enough memory for Gemini";
	case TLS_PEER_HOST: return "The certificate is for a different Gemini server";
	case TLS_PEER_DATE: return "Certificate date invalid. Check the device clock";
	case TLS_PEER_CHAIN: return "The Gemini certificate is invalid";
	case TLS_PEER_TRUNCATED: return "The Gemini connection closed early";
	case TLS_GEMINI_CHANGED: return "Gemini certificate changed. Check the server before clearing trust";
	case TLS_GEMINI_PIN_STORE: return "Could not read or save Gemini trust settings";
	case TLS_GEMINI_PIN_LIMIT: return "Gemini trust settings are full";
	default: return "Could not secure the Gemini connection";
	}
}
