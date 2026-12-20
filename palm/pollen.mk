PALM_POLLEN_SOURCES = palm/pollen.c palm/pollen/pm_psk.c palm/pollen/pm_sha256.c \
	palm/pollen/pm_chacha.c palm/pollen/pm_x25519.c palm/pollen/pm_b32.c \
	palm/pollen/pm_rand.c palm/pollen/pm_prog.c
PALM_POLLEN_HEADERS = palm/pollen.h $(wildcard palm/pollen/*.h)
