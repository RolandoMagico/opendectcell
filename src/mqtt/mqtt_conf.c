// SPDX-License-Identifier: GPL-2.0-or-later
/* dect-mqtt's settings: see mqtt_conf.h. */
#include "mqtt_conf.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int copy(char *out, size_t cap, const char *v)
{
	return (size_t)snprintf(out, cap, "%s", v) >= cap ? -1 : 0;
}

/* Only of these characters: it becomes a part of topics and JSON. */
static int word(char *out, size_t cap, const char *v, const char *set)
{
	return !*v || v[strspn(v, set)] ? -1 : copy(out, cap, v);
}

static int number(int *out, const char *v, int min, int max)
{
	char *end;
	const long n = strtol(v, &end, 10);

	if (!*v || *end || n < min || n > max)
		return -1;
	*out = (int)n;
	return 0;
}

static int conf_line(struct mqtt_conf *c, const char *k, const char *v)
{
	static const char hex[] = "0123456789abcdef";
	static const char low[] = "abcdefghijklmnopqrstuvwxyz_";

	if (!strcmp(k, "host"))
		return copy(c->host, sizeof(c->host), v);
	if (!strcmp(k, "port"))
		return number(&c->port, v, 1, 65535);
	if (!strcmp(k, "user"))
		return copy(c->user, sizeof(c->user), v);
	if (!strcmp(k, "password"))
		return copy(c->password, sizeof(c->password), v);
	if (!strcmp(k, "tls"))
		return number(&c->tls, v, 0, 1);
	if (!strcmp(k, "ca_file"))
		return copy(c->ca_file, sizeof(c->ca_file), v);
	if (!strcmp(k, "base"))
		return word(c->base, sizeof(c->base), v, hex);
	if (!strcmp(k, "heating_from"))
		return number(&c->heating_from, v, 1, 100);
	if (!strcmp(k, "device")) {
		if (c->n >= HA_DEV_MAX || strlen(v) != 4u ||
		    word(c->dev[c->n].id, sizeof(c->dev[0].id), v, hex))
			return -1;
		c->n++;
		return 0;
	}
	if (!c->n)
		return -1;
	if (!strcmp(k, "name"))
		return copy(c->dev[c->n - 1u].name, sizeof(c->dev[0].name), v);
	if (!strcmp(k, "class"))
		return word(c->dev[c->n - 1u].dev_class,
			    sizeof(c->dev[0].dev_class), v, low);
	if (!strcmp(k, "readonly"))
		return number(&c->dev[c->n - 1u].read_only, v, 0, 1);
	return -1;
}

int mqtt_conf_load(struct mqtt_conf *c, const char *path, char *err,
		   size_t cap)
{
	const char *missing;
	char line[512];
	unsigned at = 0;
	int bad = 0;
	FILE *f = fopen(path, "r");

	memset(c, 0, sizeof(*c));
	c->port = 1883;
	c->heating_from = HA_HEATING_FROM;
	if (!f) {
		snprintf(err, cap, "%s: %s", path, strerror(errno));
		return -1;
	}
	while (!bad && fgets(line, sizeof(line), f)) {
		size_t n = strlen(line);
		char *v;

		at++;
		if (!n || line[n - 1u] != '\n') {
			bad = 1;	/* too long, or cut off */
			break;
		}
		line[n - 1u] = '\0';
		if (!line[0])
			continue;
		v = strchr(line, ' ');
		if (v)
			*v++ = '\0';
		bad = conf_line(c, line, v ? v : "") != 0;
	}
	fclose(f);
	memset(line, 0, sizeof(line));
	if (bad) {
		snprintf(err, cap, "%s, line %u: not usable", path, at);
		return -1;
	}
	missing = !c->host[0] ? "host" : !c->base[0] ? "base" :
		  c->password[0] && !c->user[0] ? "username" : NULL;
	if (missing) {
		snprintf(err, cap, "option %s is missing", missing);
		return -1;
	}
	return 0;
}
