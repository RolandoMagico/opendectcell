/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * dect-mqtt's settings, as its init script writes them: one "key value" per
 * line, the value up to the end of the line. "device ID" starts a device; the
 * name, class and readonly lines behind it are its own.
 */
#ifndef OPENDECTCELL_MQTT_CONF_H
#define OPENDECTCELL_MQTT_CONF_H

#include "ule_ha.h"

struct mqtt_conf {
	char host[256];
	int  port;
	char user[128];
	char password[256];
	int  tls;
	char ca_file[256];
	char base[HA_BASE_MAX];
	int  heating_from;	/* % of a valve */
	struct {
		char id[5];
		char name[HA_NAME_MAX];
		char dev_class[24];
		int  read_only;
	} dev[HA_DEV_MAX];
	unsigned n;
};

/*
 * 0, or -1 with what is wrong in err: never a value, one could be the
 * password.
 */
int mqtt_conf_load(struct mqtt_conf *c, const char *path, char *err,
		   size_t cap);

#endif
