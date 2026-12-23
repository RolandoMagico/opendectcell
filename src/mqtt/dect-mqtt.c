// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * dect-mqtt: the ULE devices of dect-stubd in Home Assistant, over MQTT
 * (docs/home-assistant.md). A client of dect-stubd's control socket and of an
 * MQTT broker; what goes between them is ule_ha.c's.
 *
 * Two processes: the control socket is root's and has to be opened again when
 * dect-stubd restarts. The parent keeps root and only opens it, says ule-watch
 * (which takes all other commands away from the connection) and hands it to
 * the child. The child runs as an own user and does all the rest.
 */
#define _DEFAULT_SOURCE
#define _DARWIN_C_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#ifdef __linux__
#include <sys/timex.h>
#endif
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <mosquitto.h>

#include "dect_ctl.h"
#include "mqtt_conf.h"
#include "ule_ha.h"

#ifndef OPENDECTCELL_VERSION
#define OPENDECTCELL_VERSION "unknown"
#endif
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

#define CTL_PATH	"/var/run/opendectcell.sock"
/* there while ntpd says that the clock is right (opendectcell.ntp-hotplug) */
#define CLOCK_PATH	"/var/run/opendectcell/time-valid"
#define CLOCK_ASK_MS	5000u
#define RUN_USER	"opendectcell-mqtt"
#define CA_BUNDLE	"/etc/ssl/certs/ca-certificates.crt"
#define KEEPALIVE_S	15
#define CTL_RETRY_MS	5000u
#define MQTT_RETRY_MAX_MS 60000u
#define CONNACK_MS	15000u
#define STATUS_LEN	320u
#define EPOCH_MIN	1767225600	/* 2026-01-01: before, the clock is not set */

static uint64_t mono_ms(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}

/* ---- the parent ---- */

static volatile sig_atomic_t parent_stop;

static void on_term(int sig)
{
	(void)sig;
	parent_stop = 1;
}

/* Connect to dect-stubd as a watcher; -1 if it is not there. */
static int ctl_connect(const char *path)
{
	static const char hello[] = "ule-watch\n";
	struct sockaddr_un a;
	int fd;

	memset(&a, 0, sizeof(a));
	a.sun_family = AF_UNIX;
	if (strlen(path) >= sizeof(a.sun_path))
		return -1;
	memcpy(a.sun_path, path, strlen(path) + 1u);
	fd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (fd < 0)
		return -1;
	if (connect(fd, (struct sockaddr *)&a, sizeof(a)) ||
	    send(fd, hello, sizeof(hello) - 1u, MSG_NOSIGNAL) !=
	    (ssize_t)(sizeof(hello) - 1u)) {
		close(fd);
		return -1;
	}
	return fd;
}

union fd_ctl {
	struct cmsghdr h;	/* for its alignment */
	char b[CMSG_SPACE(sizeof(int))];
};

/* One byte: 'y' with the descriptor fd, or 'n'. */
static int fd_send(int to, int fd)
{
	char c = fd >= 0 ? 'y' : 'n';
	struct iovec v = { .iov_base = &c, .iov_len = 1 };
	struct msghdr m;
	union fd_ctl u;

	memset(&m, 0, sizeof(m));
	m.msg_iov = &v;
	m.msg_iovlen = 1;
	if (fd >= 0) {
		struct cmsghdr *h;

		memset(&u, 0, sizeof(u));
		m.msg_control = u.b;
		m.msg_controllen = sizeof(u.b);
		h = CMSG_FIRSTHDR(&m);
		h->cmsg_level = SOL_SOCKET;
		h->cmsg_type = SCM_RIGHTS;
		h->cmsg_len = CMSG_LEN(sizeof(int));
		memcpy(CMSG_DATA(h), &fd, sizeof(int));
	}
	return sendmsg(to, &m, MSG_NOSIGNAL) == 1 ? 0 : -1;
}

/*
 * 1: *fd holds it, 0: dect-stubd is not there, 2: the clock is set, 3: it is
 * not, -1: the parent is gone.
 */
static int fd_recv(int from, int *fd)
{
	char c = 0;
	struct iovec v = { .iov_base = &c, .iov_len = 1 };
	struct cmsghdr *h;
	struct msghdr m;
	union fd_ctl u;

	memset(&m, 0, sizeof(m));
	memset(&u, 0, sizeof(u));
	m.msg_iov = &v;
	m.msg_iovlen = 1;
	m.msg_control = u.b;
	m.msg_controllen = sizeof(u.b);
	if (recvmsg(from, &m, 0) != 1)
		return -1;
	if (c == 'T' || c == 't')
		return c == 'T' ? 2 : 3;
	h = CMSG_FIRSTHDR(&m);
	if (c != 'y' || !h || h->cmsg_type != SCM_RIGHTS)
		return 0;
	memcpy(fd, CMSG_DATA(h), sizeof(int));
	return 1;
}

/*
 * Has the clock been set since the start of the box? An old but plausible time
 * is all it has before [CR 7590AX/A-0030 §1]. With a file of one's own only that
 * file counts.
 */
static int clock_set(const char *file)
{
	struct stat st;

	if (!stat(file ? file : CLOCK_PATH, &st))
		return 1;
#ifdef __linux__
	if (!file) {
		struct timex tx;

		memset(&tx, 0, sizeof(tx));
		return adjtimex(&tx) >= 0 && !(tx.status & STA_UNSYNC);
	}
#endif
	return 0;
}

static int parent_run(int pair, pid_t child, const char *ctl, const char *clock_file)
{
	struct sigaction sa;
	int st = 0, i, fd = -1;
	char c;

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = on_term;		/* no SA_RESTART: read() ends */
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);
	while (!parent_stop && read(pair, &c, 1) == 1) {
		if (c == 't') {
			c = clock_set(clock_file) ? 'T' : 't';
			if (send(pair, &c, 1, MSG_NOSIGNAL) != 1)
				break;
			continue;
		}
		/*
		 * 'k': the child has it. Not closed before: macOS drops a
		 * socket that is only under way.
		 */
		if (fd >= 0)
			close(fd);
		fd = -1;
		if (c == 'k')
			continue;
		fd = ctl_connect(ctl);
		if (fd_send(pair, fd))
			break;
	}
	if (fd >= 0)
		close(fd);
	/* the child sees the end of the pair and says good-bye */
	close(pair);
	for (i = 0; i < 30; i++) {
		if (waitpid(child, &st, WNOHANG) == child)
			return parent_stop ? 0 : WIFEXITED(st) ?
			       WEXITSTATUS(st) : 1;
		poll(NULL, 0, 100);
	}
	kill(child, SIGKILL);
	waitpid(child, &st, 0);
	return parent_stop ? 0 : 1;
}

/* ---- the child ---- */

struct worker {
	struct ha ha;
	struct mosquitto *m;
	int pair;		/* to the parent */
	int ctl;		/* dect-stubd, -1 */
	int asked;		/* the parent looks for it */
	uint64_t ctl_at;	/* ask again then */
	char in[DECT_CTL_LINE_MAX];
	size_t in_len;
	int up;			/* 0 no, 1 waits for the CONNACK, 2 connected */
	int refused;		/* the CONNACK's code */
	uint64_t mqtt_at;	/* connect (again) then; up 1: give up then */
	unsigned wait;		/* before the next attempt, ms */
	int said;		/* the last failure is in the log */
	char err[160];		/* it, for the status file */
	uint64_t since;		/* connected since, our clock */
	int clock;		/* the wall clock has been set */
	uint64_t clock_at;	/* ask the parent again then */
	int status;		/* the status file, -1 */
	char status_is[STATUS_LEN + 1u];
};

/* The wall clock, 0 while it is not set. */
static int64_t epoch_now(const struct worker *w)
{
	const time_t t = time(NULL);

	return w->clock && t >= EPOCH_MIN ? (int64_t)t : 0;
}

/*
 * How it stands, for the page in LuCI: always the same length, so one write
 * replaces it whole.
 */
static void w_status(struct worker *w)
{
	char b[STATUS_LEN + 1u];
	int n;

	n = snprintf(b, sizeof(b), "{\"connected\":%s,\"since\":%lld,"
		     "\"base\":%s,\"error\":\"%s\"}",
		     w->up == 2 ? "true" : "false",
		     w->up == 2 && w->ha.wall ? (long long)w->ha.wall +
		     (long long)(w->since / 1000u) : 0LL,
		     w->ha.ready ? "true" : "false", w->err);
	if (w->status < 0 || n < 0 || (size_t)n >= STATUS_LEN)
		return;
	memset(b + n, ' ', STATUS_LEN - (size_t)n);
	b[STATUS_LEN - 1u] = '\n';
	b[STATUS_LEN] = 0;
	if (!strcmp(b, w->status_is))
		return;
	if (pwrite(w->status, b, STATUS_LEN, 0) == (ssize_t)STATUS_LEN)
		memcpy(w->status_is, b, sizeof(b));
}

static void w_log(void *ctx, const char *text)
{
	(void)ctx;
	printf("mqtt: %s\n", text);
}

static void w_publish(void *ctx, const char *topic, const char *payload,
		      int retain)
{
	struct worker *w = ctx;

	(void)mosquitto_publish(w->m, NULL, topic, (int)strlen(payload),
				payload, 0, retain != 0);
}

static void w_ctl_down(struct worker *w, uint64_t now)
{
	if (w->ctl >= 0)
		close(w->ctl);
	w->ctl = -1;
	w->in_len = 0;
	w->ctl_at = now + CTL_RETRY_MS;
	ha_ctl_down(&w->ha);
}

static void w_ctl(void *ctx, const char *line)
{
	struct worker *w = ctx;
	char b[128];
	const int n = snprintf(b, sizeof(b), "%s\n", line);

	/* a failure shows at the next read */
	if (w->ctl >= 0 && n > 0 && (size_t)n < sizeof(b))
		(void)send(w->ctl, b, (size_t)n, MSG_NOSIGNAL | MSG_DONTWAIT);
}

static void w_ctl_read(struct worker *w, uint64_t now)
{
	const ssize_t n = recv(w->ctl, w->in + w->in_len,
			       sizeof(w->in) - w->in_len, MSG_DONTWAIT);
	char *nl;

	if (n < 0 && (errno == EAGAIN || errno == EINTR))
		return;
	if (n <= 0) {
		w_ctl_down(w, now);
		return;
	}
	w->in_len += (size_t)n;
	while ((nl = memchr(w->in, '\n', w->in_len)) != NULL) {
		const size_t l = (size_t)(nl - w->in);

		ha_ctl_line(&w->ha, w->in, l, now);
		memmove(w->in, nl + 1, w->in_len - l - 1u);
		w->in_len -= l + 1u;
	}
	if (w->in_len == sizeof(w->in))		/* no line of dect-stubd's */
		w_ctl_down(w, now);
}

static void on_connect(struct mosquitto *m, void *ctx, int rc)
{
	struct worker *w = ctx;
	char topic[HA_TOPIC_MAX];

	if (rc) {
		w->refused = rc;
		return;
	}
	w->up = 2;
	w->wait = 0;
	w->said = 0;
	w->err[0] = 0;
	w->since = mono_ms();
	printf("mqtt: connected to the broker\n");
	ha_set_pattern(w->ha.base, topic, sizeof(topic));
	(void)mosquitto_subscribe(m, NULL, topic, 0);
	(void)mosquitto_subscribe(m, NULL, HA_BIRTH_TOPIC, 0);
	ha_mqtt_up(&w->ha, mono_ms());
}

static void on_message(struct mosquitto *m, void *ctx,
		       const struct mosquitto_message *msg)
{
	struct worker *w = ctx;

	(void)m;
	ha_message(&w->ha, msg->topic, msg->payload ? msg->payload : "",
		   msg->payload ? (size_t)msg->payloadlen : 0u, msg->retain,
		   mono_ms());
}

/* No connection: try again after 1 s, doubling to 60 s, for ever. */
static void w_mqtt_down(struct worker *w, const char *why, uint64_t now)
{
	size_t i;

	if (w->up == 2)
		ha_mqtt_down(&w->ha);
	/* it goes into JSON */
	snprintf(w->err, sizeof(w->err), "%s", why);
	for (i = 0; w->err[i]; i++)
		if ((unsigned char)w->err[i] < 0x20u || w->err[i] == '"' ||
		    w->err[i] == '\\')
			w->err[i] = '\'';
	/* once per outage, not every minute */
	if (!w->said)
		printf("mqtt: no connection to the broker: %s\n", why);
	w->said = 1;
	(void)mosquitto_disconnect(w->m);
	w->up = 0;
	w->refused = 0;
	w->wait = !w->wait ? 1000u : w->wait * 2u > MQTT_RETRY_MAX_MS ?
		  MQTT_RETRY_MAX_MS : w->wait * 2u;
	w->mqtt_at = now + w->wait;
}

static void w_mqtt_loop(struct worker *w, const struct mqtt_conf *c, int events,
			uint64_t now)
{
	int rc;

	if (!w->up) {
		if (now < w->mqtt_at)
			return;
		rc = mosquitto_connect(w->m, c->host, c->port, KEEPALIVE_S);
		now = mono_ms();	/* it may have taken a while */
		if (rc) {
			w_mqtt_down(w, rc == MOSQ_ERR_ERRNO ? strerror(errno) :
				    mosquitto_strerror(rc), now);
			return;
		}
		w->up = 1;
		w->mqtt_at = now + CONNACK_MS;
		return;
	}
	rc = MOSQ_ERR_SUCCESS;
	if (events & (POLLIN | POLLHUP | POLLERR))
		rc = mosquitto_loop_read(w->m, 1);
	if (!rc && !w->refused && mosquitto_want_write(w->m))
		rc = mosquitto_loop_write(w->m, 1);
	if (!rc && !w->refused)
		rc = mosquitto_loop_misc(w->m);
	if (w->refused)
		w_mqtt_down(w, mosquitto_connack_string(w->refused), now);
	else if (rc)
		w_mqtt_down(w, mosquitto_strerror(rc), now);
	else if (w->up == 1 && now >= w->mqtt_at)
		w_mqtt_down(w, "it does not answer", now);
}

static int child_run(int pair, const struct mqtt_conf *c, int status)
{
	static struct worker w;
	const struct ha_ops ops = { &w, w_publish, w_ctl, w_log };
	char id[64], topic[HA_TOPIC_MAX];
	unsigned i;
	int rc;

	w.pair = pair;
	w.status = status;
	w.ctl = -1;
	ha_init(&w.ha, c->base, OPENDECTCELL_VERSION, &ops);
	w.ha.heating_from = c->heating_from;
	for (i = 0; i < c->n; i++) {
		struct ha_dev *d = ha_dev(&w.ha, c->dev[i].id);

		if (!d)
			continue;
		memcpy(d->name, c->dev[i].name, sizeof(d->name));
		memcpy(d->dev_class, c->dev[i].dev_class, sizeof(d->dev_class));
		d->read_only = c->dev[i].read_only;
	}
	mosquitto_lib_init();
	snprintf(id, sizeof(id), "opendectcell-%s", c->base);
	w.m = mosquitto_new(id, true, &w);
	if (!w.m) {
		printf("mqtt: %s\n", strerror(errno));
		return 1;
	}
	mosquitto_connect_callback_set(w.m, on_connect);
	mosquitto_message_callback_set(w.m, on_message);
	ha_status_topic(c->base, topic, sizeof(topic));
	rc = mosquitto_will_set(w.m, topic, 7, "offline", 0, true);
	if (!rc && c->user[0])
		rc = mosquitto_username_pw_set(w.m, c->user, c->password[0] ?
					       c->password : NULL);
	if (!rc && c->tls)
		/* the certificate and the name in it are always checked */
		rc = mosquitto_tls_set(w.m, c->ca_file[0] ? c->ca_file :
				       CA_BUNDLE, NULL, NULL, NULL, NULL);
	if (rc) {
		printf("mqtt: settings refused%s: %s\n", c->tls ?
		       " (is the ca_file there and readable for all?)" : "",
		       mosquitto_strerror(rc));
		return 1;
	}
	for (;;) {
		struct pollfd p[3] = { { .fd = pair, .events = POLLIN },
				       { .fd = w.ctl, .events = POLLIN },
				       { .fd = -1, .events = POLLIN } };
		uint64_t now;

		if (w.up) {
			p[2].fd = mosquitto_socket(w.m);
			if (mosquitto_want_write(w.m))
				p[2].events |= POLLOUT;
		}
		if (poll(p, 3, 500) < 0) {
			if (errno != EINTR)
				break;
			memset(p, 0, sizeof(p));
		}
		now = mono_ms();
		if (p[0].revents) {
			int fd = -1, r = fd_recv(pair, &fd);

			if (r < 0)
				break;		/* the parent stops */
			if (r >= 2) {
				/* once set, it stays right */
				w.clock = r == 2;
				w.clock_at = now + CLOCK_ASK_MS;
			}
			if (r < 2)
				w.asked = 0;
			if (r == 1 && write(pair, "k", 1) != 1)
				break;
			if (r == 1)
				w.ctl = fd;
			else if (!r)
				w.ctl_at = now + CTL_RETRY_MS;
		}
		ha_clock(&w.ha, now, epoch_now(&w));
		if (w.ctl >= 0 && p[1].fd == w.ctl && p[1].revents)
			w_ctl_read(&w, now);
		if (w.ctl < 0 && !w.asked && now >= w.ctl_at) {
			if (write(pair, "c", 1) != 1)
				break;
			w.asked = 1;
		}
		if (!w.clock && now >= w.clock_at) {
			if (write(pair, "t", 1) != 1)
				break;
			w.clock_at = now + CLOCK_ASK_MS;
		}
		w_mqtt_loop(&w, c, p[2].revents, now);
		ha_tick(&w.ha, mono_ms());
		w_status(&w);
		fflush(stdout);
	}
	if (w.up == 2) {
		ha_ctl_down(&w.ha);
		(void)mosquitto_publish(w.m, NULL, topic, 7, "offline", 0,
					true);
		(void)mosquitto_disconnect(w.m);
		for (i = 0; i < 20u && mosquitto_want_write(w.m); i++) {
			(void)mosquitto_loop_write(w.m, 1);
			poll(NULL, 0, 20);
		}
	}
	w.up = 0;
	w.ha.ready = 0;
	w_status(&w);
	mosquitto_destroy(w.m);
	mosquitto_lib_cleanup();
	printf("mqtt: stopped\n");
	return 0;
}

/* For good, before anything from the network is read. */
static int drop_root(const char *user)
{
	const struct passwd *pw;

	if (getuid())
		return 0;
	pw = getpwnam(user);
	if (!pw || !pw->pw_uid) {
		fprintf(stderr, "mqtt: no user %s to run as\n", user);
		return -1;
	}
	if (setgroups(0, NULL) || setgid(pw->pw_gid) || setuid(pw->pw_uid) ||
	    !setuid(0)) {
		fprintf(stderr, "mqtt: cannot run as %s\n", user);
		return -1;
	}
	return 0;
}

int main(int argc, char **argv)
{
	static struct mqtt_conf conf;
	const char *path = NULL, *ctl = CTL_PATH, *user = RUN_USER;
	const char *status = NULL, *clock_file = NULL;
	char err[320];
	int pair[2], opt;
	pid_t pid;

	while ((opt = getopt(argc, argv, "c:f:s:t:u:V")) != -1) {
		switch (opt) {
		case 'c':
			path = optarg;
			break;
		case 'f':
			status = optarg;
			break;
		case 's':
			ctl = optarg;
			break;
		case 't':
			clock_file = optarg;
			break;
		case 'u':
			user = optarg;
			break;
		case 'V':
			printf("dect-mqtt %s\n", OPENDECTCELL_VERSION);
			return 0;
		default:
			path = NULL;
			optind = argc;
			break;
		}
	}
	if (!path || optind < argc) {
		fprintf(stderr, "usage: dect-mqtt -c CONF [-f STATUS] "
			"[-s SOCKET] [-t CLOCKFILE] [-u USER]\n"
			"dect-stubd's ULE devices for Home Assistant, over "
			"MQTT (docs/home-assistant.md)\n");
		return 2;
	}
	if (mqtt_conf_load(&conf, path, err, sizeof(err))) {
		fprintf(stderr, "mqtt: %s\n", err);
		return 1;
	}
	if (socketpair(AF_UNIX, SOCK_STREAM, 0, pair)) {
		perror("mqtt: socketpair");
		return 1;
	}
	pid = fork();
	if (pid < 0) {
		perror("mqtt: fork");
		return 1;
	}
	if (!pid) {
		close(pair[0]);
		signal(SIGTERM, SIG_IGN);	/* the parent tells it */
		signal(SIGINT, SIG_IGN);
		signal(SIGPIPE, SIG_IGN);
		/* in root's directory, so before it gives root up */
		opt = !status ? -1 : open(status, O_WRONLY | O_CREAT |
					  O_TRUNC | O_NOFOLLOW, 0644);
		if (status && opt < 0)
			perror("mqtt: the status file");
		if (drop_root(user))
			_exit(1);
		opt = child_run(pair[1], &conf, opt);
		fflush(stdout);
		_exit(opt);
	}
	close(pair[1]);
	signal(SIGPIPE, SIG_IGN);
	memset(&conf, 0, sizeof(conf));
	return parent_run(pair[0], pid, ctl, clock_file);
}
