#include <string.h>
#include <time.h>

#include "mbedtls/ctr_drbg.h"
#include "mbedtls/platform_util.h"
#include "mbedtls/ssl.h"
#include "psa/crypto.h"

#include "../../common/tls_ca_key.h"
#include "bridge.h"

static unsigned long stack[3072] __attribute__((aligned(8)));
static const void *emulator;
static unsigned long callback_address;
typedef unsigned long call_68k_fn(const void *, unsigned long, const void *, unsigned long);
static call_68k_fn *call_68k;

static mbedtls_ssl_context ssl;
static mbedtls_ssl_config config;
static mbedtls_ctr_drbg_context rng;
static int bundle_error;
static int seed_used;

unsigned long palm_arm_on_stack(unsigned long (*fn)(void *), void *data, void *top);

static unsigned long read_word(const unsigned char *bytes)
{
	return ((unsigned long)bytes[0] << 24) | ((unsigned long)bytes[1] << 16) |
	       ((unsigned long)bytes[2] << 8) | bytes[3];
}

static void put_word(unsigned char *bytes, unsigned long value)
{
	bytes[0] = (unsigned char)(value >> 24);
	bytes[1] = (unsigned char)(value >> 16);
	bytes[2] = (unsigned char)(value >> 8);
	bytes[3] = (unsigned char)value;
}

static long callback(unsigned long operation, unsigned long first, unsigned long second)
{
	unsigned char args[12];

	put_word(args, operation);
	put_word(args + 4, first);
	put_word(args + 8, second);
	return (long)call_68k(emulator, callback_address, args, sizeof(args));
}

void *palm_tls_calloc(size_t count, size_t size)
{
	if (!size || !count || count > SIZE_MAX / size)
		return NULL;
	return (void *)callback(ARM_ALLOC, count * size, 0);
}

void palm_tls_free(void *memory)
{
	if (memory)
		callback(ARM_FREE, (unsigned long)memory, 0);
}

unsigned long palm_tls_time(unsigned long *result)
{
	unsigned long seconds = (unsigned long)callback(ARM_TIME, 0, 0);

	if (result)
		*result = seconds;
	return seconds;
}

mbedtls_ms_time_t mbedtls_ms_time(void)
{
	return (mbedtls_ms_time_t)palm_tls_time(NULL) * 1000;
}

static unsigned int leap_year(unsigned int year)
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
	out->tm_min = rest % 3600 / 60;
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

static int seed_once(void *context, unsigned char *data, size_t length)
{
	int *used = context;

	if (*used || length != ARM_SEED_SIZE)
		return -1;
	*used = 1;
	return callback(ARM_SEED_READ, (unsigned long)data, 0) == ARM_READY ? 0 : -1;
}

static int init_random(void)
{
	unsigned char replacement[ARM_SEED_SIZE];
	static const unsigned char name[] = "pElinks Palm TLS";
	unsigned char personal[sizeof(name) + ARM_DEVICE_SIZE] = {0};
	int status = ARM_BAD_SEED;

	/* The saved seed is the secret. This keeps two Palms with a copied seed apart. */
	memcpy(personal, name, sizeof(name));
	callback(ARM_DEVICE, (unsigned long)(personal + sizeof(name)), 0);

	seed_used = 0;
	mbedtls_ctr_drbg_set_entropy_len(&rng, ARM_SEED_SIZE);
	if (mbedtls_ctr_drbg_seed(&rng, seed_once, &seed_used, personal, sizeof(personal)) == 0 &&
	    mbedtls_ctr_drbg_random(&rng, replacement, sizeof(replacement)) == 0)
		status = callback(ARM_SEED_SAVE, (unsigned long)replacement, 0) == ARM_READY ?
			 ARM_READY : ARM_SEED_SAVE_FAILED;
	mbedtls_platform_zeroize(replacement, sizeof(replacement));
	return status;
}

psa_status_t mbedtls_psa_external_get_random(mbedtls_psa_external_random_context_t *context,
					    uint8_t *output, size_t size, size_t *length)
{
	(void)context;
	*length = 0;
	if (mbedtls_ctr_drbg_random(&rng, output, size) != 0)
		return PSA_ERROR_INSUFFICIENT_ENTROPY;
	*length = size;
	return PSA_SUCCESS;
}

static int lookup_ca(void *context, const mbedtls_x509_crt *child, mbedtls_x509_crt **candidates)
{
	unsigned char key[32];
	unsigned char *der = NULL;
	mbedtls_x509_crt *list = NULL;
	int result = MBEDTLS_ERR_X509_FILE_IO_ERROR;
	long index = 1;
	long size;

	(void)context;
	*candidates = NULL;
	if (issuer_key(&child->issuer, key) != 0)
		goto failed;
	while ((index = callback(ARM_CA_FIND, (unsigned long)key, index)) > 0) {
		mbedtls_x509_crt *parsed;
		int parse_result;

		size = callback(ARM_CA_READ, index, 0);
		if (size <= 0 || size > ARM_CA_MAX_SIZE)
			goto failed;
		der = palm_tls_calloc(1, size);
		if (!der)
			goto no_memory;
		if (callback(ARM_CA_READ, index, (unsigned long)der) != size)
			goto failed;
		parsed = palm_tls_calloc(1, sizeof(*parsed));
		if (!parsed)
			goto no_memory;
		mbedtls_x509_crt_init(parsed);
		parse_result = mbedtls_x509_crt_parse_der(parsed, der, size);
		palm_tls_free(der);
		der = NULL;
		if (parse_result == 0) {
			parsed->next = list;
			list = parsed;
		} else {
			/* Unsupported roots may coexist with supported ones. */
			mbedtls_x509_crt_free(parsed);
			palm_tls_free(parsed);
			if (parse_result == MBEDTLS_ERR_X509_ALLOC_FAILED)
				goto no_memory;
		}
		++index;
	}
	if (index < 0)
		goto failed;
	*candidates = list;
	return 0;

no_memory:
	result = MBEDTLS_ERR_X509_ALLOC_FAILED;
failed:
	bundle_error = result == MBEDTLS_ERR_X509_ALLOC_FAILED ? ARM_NO_MEMORY : ARM_BAD_CA_BUNDLE;
	palm_tls_free(der);
	mbedtls_x509_crt_free(list);
	palm_tls_free(list);
	return result;
}

static int bio_send(void *context, const unsigned char *data, size_t size)
{
	long result;

	(void)context;
	result = callback(ARM_SEND, (unsigned long)data, size);
	if (result > 0)
		return (int)result;
	return result == ARM_AGAIN ? MBEDTLS_ERR_SSL_WANT_WRITE : MBEDTLS_ERR_SSL_INTERNAL_ERROR;
}

static int bio_receive(void *context, unsigned char *data, size_t size)
{
	long result;

	(void)context;
	result = callback(ARM_RECEIVE, (unsigned long)data, size);
	if (result >= 0)
		return (int)result;
	return result == ARM_AGAIN ? MBEDTLS_ERR_SSL_WANT_READ : MBEDTLS_ERR_SSL_INTERNAL_ERROR;
}

static long tls_error(int status)
{
	uint32_t flags = mbedtls_ssl_get_verify_result(&ssl);

	if (bundle_error)
		return bundle_error;
	if (flags && flags != (uint32_t)-1) {
		if (flags & MBEDTLS_X509_BADCERT_CN_MISMATCH)
			return ARM_BAD_HOSTNAME;
		if (flags & (MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE))
			return ARM_BAD_CERT_DATE;
		return ARM_BAD_CHAIN;
	}
	if (status == MBEDTLS_ERR_SSL_ALLOC_FAILED || status == MBEDTLS_ERR_X509_ALLOC_FAILED)
		return ARM_NO_MEMORY;
	return ARM_FAILED;
}

static long open_tls(const char *host, int gemini)
{
	int status;

	if (palm_tls_time(NULL) < 1704067200UL)
		return ARM_BAD_CLOCK;
	mbedtls_ssl_init(&ssl);
	mbedtls_ssl_config_init(&config);
	mbedtls_ctr_drbg_init(&rng);
	bundle_error = 0;
	status = init_random();
	if (status != ARM_READY)
		return status;
	if (psa_crypto_init() != PSA_SUCCESS)
		return ARM_FAILED;
	status = mbedtls_ssl_config_defaults(&config, MBEDTLS_SSL_IS_CLIENT,
					     MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
	if (status)
		return tls_error(status);
	mbedtls_ssl_conf_min_tls_version(&config, MBEDTLS_SSL_VERSION_TLS1_2);
	mbedtls_ssl_conf_rng(&config, mbedtls_ctr_drbg_random, &rng);
	if (gemini) {
		/* Gemini authenticates the peer with a saved fingerprint after the handshake. */
		mbedtls_ssl_conf_authmode(&config, MBEDTLS_SSL_VERIFY_OPTIONAL);
	} else {
		mbedtls_ssl_conf_authmode(&config, MBEDTLS_SSL_VERIFY_REQUIRED);
		mbedtls_ssl_conf_ca_cb(&config, lookup_ca, NULL);
	}
	status = mbedtls_ssl_setup(&ssl, &config);
	if (!status)
		status = mbedtls_ssl_set_hostname(&ssl, host);
	if (status)
		return tls_error(status);
	mbedtls_ssl_set_bio(&ssl, NULL, bio_send, bio_receive, NULL);
	return ARM_READY;
}

static unsigned long unix_time(const mbedtls_x509_time *time)
{
	static const unsigned short days_before[] = {0, 31, 59, 90, 120, 151,
						     181, 212, 243, 273, 304, 334};
	unsigned long days;
	int year;

	if (time->year < 1970 || time->mon < 1 || time->mon > 12)
		return 0;
	if (time->year > 2105)
		return 0xffffffffUL;
	days = days_before[time->mon - 1] + time->day - 1 + (time->mon > 2 && leap_year(time->year));
	for (year = 1970; year < time->year; ++year)
		days += 365UL + leap_year(year);
	return days * 86400UL + time->hour * 3600UL + time->min * 60UL + time->sec;
}

static long gemini_fingerprint(unsigned char output[ARM_FINGERPRINT_SIZE + ARM_EXPIRY_SIZE])
{
	const mbedtls_x509_crt *peer = mbedtls_ssl_get_peer_cert(&ssl);
	uint32_t flags = mbedtls_ssl_get_verify_result(&ssl);

	if (!peer || flags == (uint32_t)-1)
		return ARM_BAD_CHAIN;
	if (flags & ~MBEDTLS_X509_BADCERT_NOT_TRUSTED)
		return tls_error(MBEDTLS_ERR_X509_CERT_VERIFY_FAILED);
	put_word(output + ARM_FINGERPRINT_SIZE, unix_time(&peer->valid_to));
	return mbedtls_sha256(peer->raw.p, peer->raw.len, output, 0) == 0 ? ARM_READY : ARM_FAILED;
}

static int want_io(int status)
{
	return status == MBEDTLS_ERR_SSL_WANT_READ || status == MBEDTLS_ERR_SSL_WANT_WRITE ||
	       status == MBEDTLS_ERR_SSL_CRYPTO_IN_PROGRESS;
}

static unsigned long run(void *data)
{
	const unsigned char *args = data;
	unsigned long operation = read_word(args);
	void *buffer = (void *)read_word(args + 4);
	size_t size = read_word(args + 8);
	int status;

	switch (operation) {
	case ARM_OPEN:
	case ARM_OPEN_GEMINI:
		return open_tls(buffer, operation == ARM_OPEN_GEMINI);
	case ARM_HANDSHAKE:
		status = mbedtls_ssl_handshake_step(&ssl);
		if (!status)
			return mbedtls_ssl_is_handshake_over(&ssl) ? ARM_READY : ARM_AGAIN;
		return want_io(status) ? ARM_AGAIN : tls_error(status);
	case ARM_GEMINI_FINGERPRINT:
		return gemini_fingerprint(buffer);
	case ARM_READ:
		status = mbedtls_ssl_read(&ssl, buffer, size);
		if (status == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY)
			return ARM_EOF;
		if (!status || status == MBEDTLS_ERR_SSL_CONN_EOF)
			return ARM_TRUNCATED;
		break;
	case ARM_WRITE:
		status = mbedtls_ssl_write(&ssl, buffer, size);
		break;
	case ARM_CLOSE:
		mbedtls_ssl_free(&ssl);
		mbedtls_ssl_config_free(&config);
		mbedtls_psa_crypto_free();
		mbedtls_ctr_drbg_free(&rng);
		return ARM_READY;
	default:
		return ARM_FAILED;
	}

	if (status > 0)
		return status;
	return want_io(status) ? ARM_AGAIN : tls_error(status);
}

unsigned long __attribute__((section(".text.entry")))
palm_arm_entry(const void *emul, void *data, call_68k_fn *call)
{
	emulator = emul;
	call_68k = call;
	callback_address = read_word((const unsigned char *)data + 12);
	return palm_arm_on_stack(run, data, stack + sizeof(stack) / sizeof(stack[0]));
}
