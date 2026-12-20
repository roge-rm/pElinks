#ifndef PM_PLAT_H
#define PM_PLAT_H

unsigned long pm_plat_time(void);
unsigned long pm_plat_entropy(unsigned char *buf, unsigned long len);
unsigned long pm_plat_seed_load(unsigned char *buf, unsigned long len);
int pm_plat_seed_save(const unsigned char *buf, unsigned long len);

#endif
