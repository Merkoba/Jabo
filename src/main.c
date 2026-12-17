/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "annot.h"
#include "clipboard.h"
#include "conf.h"
#include "geom.h"
#include "image.h"
#include "kwin.h"
#include "notify.h"
#include "region.h"

#define DEFAULT_NAME "ss_%Y%m%d_%H%M"
#define DEFAULT_QUALITY 90

enum {
	EXIT_OK = 0,
	EXIT_ERROR = 1,
	EXIT_CANCELLED = 2,
};

enum {
	OPT_SHADOW = 256,
	OPT_NO_DECORATION,
	OPT_FONT,
	OPT_HINTS,
	OPT_NO_MAGNIFIER,
	OPT_NO_SNAP,
	OPT_LAST,
	OPT_GEOMETRY,
	OPT_FORMAT,
	OPT_QUALITY,
	OPT_NAME,
	OPT_NOTIFY,
	OPT_ASPECT,
	OPT_SIZE,
	OPT_COLOR_FORMAT,
	OPT_ANNOTATE_COLOR,
	OPT_ANNOTATE_WIDTH,
	OPT_EXEC,
	OPT_CONFIG,
	OPT_NO_CONFIG,
};

struct config {
	const char *mode;
	const char *dir;
	const char *file;
	const char *monitor;
	const char *font;
	const char *name;
	const char *exec;
	double wait;
	bool no_save, no_clipboard;
	bool cursor, shadow, no_decoration, hints;
	bool no_magnifier, no_snap, notify;
	bool last, have_geometry, have_format;
	struct rect geometry;
	enum image_format format;
	int quality;
	int aspect_num, aspect_den;
	int size_w, size_h;
	enum color_format color_format;
	bool have_annotate_color;
	uint32_t annotate_color;
	double annotate_width;
};

/* The latest complaint, kept for the notification that reports a failure. */
static char complaint[512];

void complain(const char *fmt, ...) {
	va_list args;

	va_start(args, fmt);
	vsnprintf(complaint, sizeof(complaint), fmt, args);
	va_end(args);
	fprintf(stderr, "jabo: %s\n", complaint);
}

static void usage(FILE *out) {
	fputs(
		"Usage: jabo <mode> [options]\n"
		"\n"
		"Modes:\n"
		"  region    Freeze the screen and select a rectangle\n"
		"  window    The active window\n"
		"  monitor   The active monitor (or the one named with --monitor)\n"
		"  all       Every monitor in one image\n"
		"  color     Freeze the screen and pick the colour of a pixel\n"
		"\n"
		"Options:\n"
		"  -d, --dir DIR        Save into DIR (default: <Pictures>/Screenshots)\n"
		"  -f, --file FILE      Save to exactly this file instead; - writes the\n"
		"                       image to standard output\n"
		"  -n, --no-save        Do not write a file\n"
		"  -c, --no-clipboard   Do not copy the image to the clipboard\n"
		"  -m, --monitor NAME   Monitor for monitor mode and --geometry (e.g. DP-1)\n"
		"  -p, --pointer        Include the mouse pointer\n"
		"  -w, --wait SECONDS   Wait before capturing\n"
		"      --format FORMAT  File format: png, jpg or webp (default: png, or\n"
		"                       what the name given to --file ends in)\n"
		"      --quality N      jpg and webp: 1 to 100 (default: 90); webp at 100\n"
		"                       is lossless\n"
		"      --name PATTERN   File name without the extension, as a strftime\n"
		"                       pattern (default: " DEFAULT_NAME ")\n"
		"      --notify         Show a notification after a capture too, not only\n"
		"                       when one fails\n"
		"      --exec COMMAND   Run COMMAND through sh once the file is saved,\n"
		"                       with its path as $1 and in $JABO_FILE; a\n"
		"                       command without a $ gets the path put after it\n"
		"      --shadow         Window mode: include the window's shadow\n"
		"      --no-decoration  Window mode: leave out the title bar and borders\n"
		"      --last           Region mode: capture the last selected region\n"
		"                       again, without asking\n"
		"      --geometry X,Y,WxH\n"
		"                       Region mode: capture this rectangle of the monitor\n"
		"                       (in its own pixels), without asking\n"
		"      --aspect W:H     Region mode: keep the rectangle in this shape,\n"
		"                       16:9 for instance\n"
		"      --size WxH       Region mode: a rectangle of exactly this size, in\n"
		"                       the monitor's pixels, that is only put in place\n"
		"      --font FAMILY    Region mode: font of the overlay (default: sans-serif)\n"
		"      --hints          Region mode: show the controls at the bottom\n"
		"      --no-magnifier   Region mode: no close-up next to the pointer\n"
		"      --no-snap        Region mode: a click does not select a window\n"
		"      --annotate-color COLOR\n"
		"                       Region mode: the colour annotations start in,\n"
		"                       #rrggbb or a name (default: red)\n"
		"      --annotate-width N\n"
		"                       Region mode: how wide lines are drawn, in\n"
		"                       pixels, which also sizes text (default: 4)\n"
		"      --color-format FORMAT\n"
		"                       Color mode: hex, rgb or hsl (default: hex)\n"
		"      --config FILE    Read the defaults from FILE instead of\n"
		"                       <config>/jabo/config\n"
		"      --no-config      Do not read a configuration file\n"
		"  -h, --help           Show this help\n"
		"  -V, --version        Show the version\n"
		"\n"
		"In region mode: drag to draw a rectangle, or click a window to select\n"
		"it, then drag the rectangle or its edges to adjust it. Holding Shift\n"
		"while dragging makes it a square. The arrow keys move it by a pixel\n"
		"and with Ctrl resize it; Shift makes that ten. Enter, Ctrl+S or a\n"
		"double click captures, Escape or a right click cancels.\n"
		"\n"
		"The strip of tools by the rectangle draws onto it: an arrow (A), a\n"
		"pencil (P), a rectangle that makes a mosaic of what is under it (R)\n"
		"and text (T), in the colour picked next to them. Shift keeps a line\n"
		"straight, Ctrl+Z or the undo button takes the last one back, and\n"
		"Escape puts the tool down. With text, a click starts writing, Enter\n"
		"finishes and Shift+Enter starts a new line.\n"
		"\n"
		"In color mode a click, or Enter, takes the colour under the pointer.\n"
		"It is printed and copied to the clipboard as text; no file is written.\n"
		"\n"
		"The configuration file sets defaults, one long option to a line and\n"
		"without the dashes: \"format = webp\", \"hints\", \"no-snap = no\".\n"
		"\n"
		"The path of the saved file is printed on standard output, or with\n"
		"--file - the image itself.\n"
		"Only one jabo runs at a time; a second one exits with an error.\n"
		"A failure is also shown as a notification when jabo was not started\n"
		"from a terminal.\n"
		"Exit status: 0 captured, 1 error, 2 cancelled.\n",
		out);
}

/* ------------------------------------------------------------------------
 * Where the file goes
 * --------------------------------------------------------------------- */

static char *pictures_dir(void) {
	const char *home = getenv("HOME");
	const char *config = getenv("XDG_CONFIG_HOME");
	char *path = NULL, *result = NULL;

	if (!home || !*home) {
		return strdup(".");
	}

	if (config && *config) {
		if (asprintf(&path, "%s/user-dirs.dirs", config) < 0) {
			path = NULL;
		}
	}
	else if (asprintf(&path, "%s/.config/user-dirs.dirs", home) < 0) {
		path = NULL;
	}

	FILE *fp = path ? fopen(path, "r") : NULL;
	free(path);

	if (fp) {
		static const char key[] = "XDG_PICTURES_DIR=\"";
		char line[4096];

		while (!result && fgets(line, sizeof(line), fp)) {
			char *value = line + strspn(line, " \t");

			if (strncmp(value, key, sizeof(key) - 1) != 0) {
				continue;
			}

			value += sizeof(key) - 1;
			char *end = strchr(value, '"');

			if (!end) {
				continue;
			}

			*end = '\0';

			if (strncmp(value, "$HOME", 5) == 0) {
				if (asprintf(&result, "%s%s", home, value + 5) < 0) {
					result = NULL;
				}
			}
			else if (value[0] == '/') {
				result = strdup(value);
			}
		}

		fclose(fp);
	}

	if (!result && asprintf(&result, "%s/Pictures", home) < 0) {
		result = NULL;
	}

	return result;
}

static bool make_dirs(const char *dir) {
	if (!*dir) {
		errno = ENOENT;
		return false;
	}

	char *copy = strdup(dir);

	if (!copy) {
		return false;
	}

	for (char *p = copy + 1; *p; p++) {
		if (*p == '/') {
			*p = '\0';
			mkdir(copy, 0755);
			*p = '/';
		}
	}

	bool ok = mkdir(copy, 0755) == 0 || errno == EEXIST;
	free(copy);
	return ok;
}

static bool write_all(int fd, const uint8_t *data, size_t len) {
	while (len > 0) {
		ssize_t n = write(fd, data, len);

		if (n < 0 && errno == EINTR) {
			continue;
		}

		if (n <= 0) {
			return false;
		}

		data += n;
		len -= (size_t)n;
	}

	return true;
}

/* --file - : the image goes down standard output, and there is no file. */
static bool to_stdout(const struct config *cfg) {
	return cfg->file && strcmp(cfg->file, "-") == 0;
}

/* Writes the image where it was asked to go. *out is the path of the file,
 * or stays NULL when the image went to standard output. */
static bool save(const struct config *cfg, const uint8_t *data, size_t len, char **out) {
	char *path = NULL;
	int fd = -1;

	if (to_stdout(cfg)) {
		if (!write_all(STDOUT_FILENO, data, len)) {
			complain("could not write the image to standard output: %s", strerror(errno));
			return false;
		}

		return true;
	}

	if (cfg->file) {
		path = strdup(cfg->file);
		fd = path ? open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644) : -1;
	}
	else {
		char *dir = NULL;

		if (cfg->dir) {
			dir = strdup(cfg->dir);
		}
		else {
			char *pictures = pictures_dir();

			if (pictures && asprintf(&dir, "%s/Screenshots", pictures) < 0) {
				dir = NULL;
			}

			free(pictures);
		}

		if (!dir || !make_dirs(dir)) {
			complain("could not create %s: %s", dir ? dir : "the screenshot folder", strerror(errno));
			free(dir);
			return false;
		}

		const char *pattern = cfg->name ? cfg->name : DEFAULT_NAME;
		const char *ext = image_format_extension(cfg->format);
		char stamp[256];
		time_t now = time(NULL);
		struct tm tm;

		localtime_r(&now, &tm);

		if (strftime(stamp, sizeof(stamp), pattern, &tm) == 0 || strchr(stamp, '/')) {
			complain("--name \"%s\" does not make a file name", pattern);
			free(dir);
			return false;
		}

		/* Two captures with the same name get a suffix, nothing is ever
		 * overwritten. */
		for (int i = 1; i < 1000 && fd < 0; i++) {
			free(path);
			path = NULL;

			int r = i == 1 ?
				asprintf(&path, "%s/%s.%s", dir, stamp, ext) :
				asprintf(&path, "%s/%s_%d.%s", dir, stamp, i, ext);

			if (r < 0) {
				path = NULL;
				break;
			}

			fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);

			if (fd < 0 && errno != EEXIST) {
				break;
			}
		}

		free(dir);
	}

	if (fd < 0) {
		complain("could not create %s: %s", path ? path : "the file", strerror(errno));
		free(path);
		return false;
	}

	bool ok = write_all(fd, data, len);

	if (close(fd) != 0) {
		ok = false;
	}

	if (!ok) {
		complain("could not write %s: %s", path, strerror(errno));
		free(path);
		return false;
	}

	*out = path;
	return true;
}

/* ------------------------------------------------------------------------
 * --exec: a command that is given the file
 * --------------------------------------------------------------------- */

/* Runs the command through the shell and waits for it. The path is its $1
 * and its JABO_FILE; a command that has no $ in it, a plain "gimp", could
 * not get at either, so it gets the path as its last argument instead. */
static bool run_command(const char *command, const char *path) {
	char *script = NULL;

	if (!strchr(command, '$') && asprintf(&script, "%s \"$@\"", command) < 0) {
		complain("out of memory");
		return false;
	}

	fflush(NULL);

	pid_t pid = fork();

	if (pid < 0) {
		complain("--exec: fork: %s", strerror(errno));
		free(script);
		return false;
	}

	if (pid == 0) {
		setenv("JABO_FILE", path, 1);
		execl("/bin/sh", "sh", "-c", script ? script : command, "jabo", path, (char *)NULL);
		fprintf(stderr, "jabo: --exec: /bin/sh: %s\n", strerror(errno));
		_exit(127);
	}

	free(script);

	int wstatus = 0;

	while (waitpid(pid, &wstatus, 0) < 0) {
		if (errno != EINTR) {
			complain("--exec: waitpid: %s", strerror(errno));
			return false;
		}
	}

	if (WIFEXITED(wstatus) && WEXITSTATUS(wstatus) == 0) {
		return true;
	}

	if (WIFSIGNALED(wstatus)) {
		complain("the screenshot was saved to %s, but the --exec command was killed by signal %d",
			path, WTERMSIG(wstatus));
	}
	else {
		complain("the screenshot was saved to %s, but the --exec command failed with status %d",
			path, WEXITSTATUS(wstatus));
	}

	return false;
}

/* ------------------------------------------------------------------------
 * The last region: remembered between runs, for --last
 * --------------------------------------------------------------------- */

static char *last_path(bool create) {
	const char *state = getenv("XDG_STATE_HOME");
	const char *home = getenv("HOME");
	char *dir = NULL, *path = NULL;

	if (state && *state) {
		if (asprintf(&dir, "%s/jabo", state) < 0) {
			dir = NULL;
		}
	}
	else if (home && *home) {
		if (asprintf(&dir, "%s/.local/state/jabo", home) < 0) {
			dir = NULL;
		}
	}

	if (dir && (!create || make_dirs(dir)) && asprintf(&path, "%s/last-region", dir) < 0) {
		path = NULL;
	}

	free(dir);
	return path;
}

/* One line: the rectangle, then the monitor's name. Not being able to keep
 * it is no reason to fail a capture that worked. */
static void last_store(const char *output, struct rect r) {
	char *path = last_path(true);
	FILE *fp = path ? fopen(path, "w") : NULL;

	if (fp) {
		fprintf(fp, "%d,%d,%dx%d %s\n", r.x, r.y, r.w, r.h, output);
		fclose(fp);
	}

	free(path);
}

static bool last_load(char **output, struct rect *r) {
	char *path = last_path(false);
	FILE *fp = path ? fopen(path, "r") : NULL;
	char line[512];
	bool ok = false;

	free(path);

	if (fp && fgets(line, sizeof(line), fp)) {
		char *space = strchr(line, ' ');

		line[strcspn(line, "\n")] = '\0';

		if (space) {
			*space = '\0';
			ok = rect_parse(line, r) && space[1] && (*output = strdup(space + 1));
		}
	}

	if (fp) {
		fclose(fp);
	}

	return ok;
}

/* A rectangle of one monitor, with nothing put on screen. */
static struct image *capture_rect(const char *monitor, struct rect r, bool cursor) {
	struct image *screen = kwin_capture_screen(monitor, cursor);

	if (!screen) {
		return NULL;
	}

	struct image *img = image_crop(screen, r);

	if (!img) {
		complain("the region %d,%d,%dx%d lies outside the monitor, which is %dx%d",
			r.x, r.y, r.w, r.h, screen->width, screen->height);
	}

	image_free(screen);
	return img;
}

/* ------------------------------------------------------------------------
 * One at a time
 * --------------------------------------------------------------------- */

/* Takes the lock that keeps two captures from running at once. Returns its
 * descriptor, -1 when another jabo already holds it, or -2 when there is
 * nowhere to keep a lock, in which case jabo carries on without one. The
 * kernel drops the lock when the process ends, however it ends. */
static int lock_instance(void) {
	const char *runtime = getenv("XDG_RUNTIME_DIR");
	char *path = NULL;
	int r = runtime && *runtime ?
		asprintf(&path, "%s/jabo.lock", runtime) :
		asprintf(&path, "/tmp/jabo-%u.lock", (unsigned)getuid());

	if (r < 0) {
		return -2;
	}

	int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
	free(path);

	if (fd < 0) {
		return -2;
	}

	if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
		int busy = errno == EWOULDBLOCK;
		close(fd);
		return busy ? -1 : -2;
	}

	return fd;
}

/* ------------------------------------------------------------------------
 * Options
 * --------------------------------------------------------------------- */

static const struct option options[] = {
	{ "dir", required_argument, NULL, 'd' },
	{ "file", required_argument, NULL, 'f' },
	{ "no-save", no_argument, NULL, 'n' },
	{ "no-clipboard", no_argument, NULL, 'c' },
	{ "monitor", required_argument, NULL, 'm' },
	{ "pointer", no_argument, NULL, 'p' },
	{ "wait", required_argument, NULL, 'w' },
	{ "shadow", no_argument, NULL, OPT_SHADOW },
	{ "no-decoration", no_argument, NULL, OPT_NO_DECORATION },
	{ "font", required_argument, NULL, OPT_FONT },
	{ "hints", no_argument, NULL, OPT_HINTS },
	{ "no-magnifier", no_argument, NULL, OPT_NO_MAGNIFIER },
	{ "no-snap", no_argument, NULL, OPT_NO_SNAP },
	{ "last", no_argument, NULL, OPT_LAST },
	{ "geometry", required_argument, NULL, OPT_GEOMETRY },
	{ "format", required_argument, NULL, OPT_FORMAT },
	{ "quality", required_argument, NULL, OPT_QUALITY },
	{ "name", required_argument, NULL, OPT_NAME },
	{ "notify", no_argument, NULL, OPT_NOTIFY },
	{ "exec", required_argument, NULL, OPT_EXEC },
	{ "aspect", required_argument, NULL, OPT_ASPECT },
	{ "size", required_argument, NULL, OPT_SIZE },
	{ "color-format", required_argument, NULL, OPT_COLOR_FORMAT },
	{ "annotate-color", required_argument, NULL, OPT_ANNOTATE_COLOR },
	{ "annotate-width", required_argument, NULL, OPT_ANNOTATE_WIDTH },
	{ "config", required_argument, NULL, OPT_CONFIG },
	{ "no-config", no_argument, NULL, OPT_NO_CONFIG },
	{ "help", no_argument, NULL, 'h' },
	{ "version", no_argument, NULL, 'V' },
	{ 0 },
};

#define SHORT_OPTIONS "d:f:ncm:pw:hV"

/* Takes one option into the configuration, wherever it was given: `arg` is
 * its value, or for a switch `on` says which way it goes. A value that will
 * not do is refused with the reason in `why`. */
static bool apply(struct config *cfg, int opt, const char *arg, bool on,
		char *why, size_t len) {
	char *end = NULL;

	switch (opt) {
	case 'd':
		cfg->dir = arg;
		break;
	case 'f':
		cfg->file = arg;
		break;
	case 'n':
		cfg->no_save = on;
		break;
	case 'c':
		cfg->no_clipboard = on;
		break;
	case 'm':
		cfg->monitor = arg;
		break;
	case 'p':
		cfg->cursor = on;
		break;
	case 'w':
		cfg->wait = strtod(arg, &end);

		if (end == arg || *end || !(cfg->wait >= 0 && cfg->wait <= 3600)) {
			snprintf(why, len, "wait wants a number of seconds, not \"%s\"", arg);
			return false;
		}

		break;
	case OPT_SHADOW:
		cfg->shadow = on;
		break;
	case OPT_NO_DECORATION:
		cfg->no_decoration = on;
		break;
	case OPT_FONT:
		cfg->font = arg;
		break;
	case OPT_HINTS:
		cfg->hints = on;
		break;
	case OPT_NO_MAGNIFIER:
		cfg->no_magnifier = on;
		break;
	case OPT_NO_SNAP:
		cfg->no_snap = on;
		break;
	case OPT_LAST:
		cfg->last = on;
		break;
	case OPT_GEOMETRY:
		if (!rect_parse(arg, &cfg->geometry)) {
			snprintf(why, len, "geometry wants X,Y,WxH, not \"%s\"", arg);
			return false;
		}

		cfg->have_geometry = true;
		break;
	case OPT_FORMAT:
		if (!image_format_from_name(arg, &cfg->format)) {
			snprintf(why, len, "format wants png, jpg or webp, not \"%s\"", arg);
			return false;
		}

		cfg->have_format = true;
		break;
	case OPT_QUALITY: {
		long quality = strtol(arg, &end, 10);

		if (end == arg || *end || quality < 1 || quality > 100) {
			snprintf(why, len, "quality wants a number from 1 to 100, not \"%s\"", arg);
			return false;
		}

		cfg->quality = (int)quality;
		break;
	}
	case OPT_NAME:
		cfg->name = arg;
		break;
	case OPT_NOTIFY:
		cfg->notify = on;
		break;
	case OPT_EXEC:
		/* An empty one is none, which is how the command line gets rid of
		 * the one in the configuration file. */
		cfg->exec = *arg ? arg : NULL;
		break;
	case OPT_ASPECT:
		if (!aspect_parse(arg, &cfg->aspect_num, &cfg->aspect_den)) {
			snprintf(why, len, "aspect wants a ratio like 16:9, not \"%s\"", arg);
			return false;
		}

		/* A shape and a size cannot both hold: the one given last does. */
		cfg->size_w = cfg->size_h = 0;
		break;
	case OPT_SIZE:
		if (!size_parse(arg, &cfg->size_w, &cfg->size_h)) {
			snprintf(why, len, "size wants WxH, not \"%s\"", arg);
			return false;
		}

		cfg->aspect_num = cfg->aspect_den = 0;
		break;
	case OPT_COLOR_FORMAT:
		if (!color_format_from_name(arg, &cfg->color_format)) {
			snprintf(why, len, "color-format wants hex, rgb or hsl, not \"%s\"", arg);
			return false;
		}

		break;
	case OPT_ANNOTATE_COLOR:
		if (!annot_color_parse(arg, &cfg->annotate_color)) {
			snprintf(why, len, "annotate-color wants #rrggbb or a name like red, not \"%s\"", arg);
			return false;
		}

		cfg->have_annotate_color = true;
		break;
	case OPT_ANNOTATE_WIDTH:
		cfg->annotate_width = strtod(arg, &end);

		if (end == arg || *end || !(cfg->annotate_width >= 1 && cfg->annotate_width <= 64)) {
			snprintf(why, len, "annotate-width wants a number from 1 to 64, not \"%s\"", arg);
			return false;
		}

		break;
	default:
		break;
	}

	return true;
}

/* ------------------------------------------------------------------------
 * The configuration file: the same options, as defaults
 * --------------------------------------------------------------------- */

static char *config_path(void) {
	const char *config = getenv("XDG_CONFIG_HOME");
	const char *home = getenv("HOME");
	char *path = NULL;

	if (config && *config) {
		if (asprintf(&path, "%s/jabo/config", config) < 0) {
			path = NULL;
		}
	}
	else if (home && *home) {
		if (asprintf(&path, "%s/.config/jabo/config", home) < 0) {
			path = NULL;
		}
	}

	return path;
}

/* What only makes sense for one capture, or before the file is read. */
static bool config_refuses(int opt) {
	return opt == 'f' || opt == 'h' || opt == 'V' || opt == OPT_LAST ||
		opt == OPT_GEOMETRY || opt == OPT_CONFIG || opt == OPT_NO_CONFIG;
}

/* A value from the file, kept for as long as jabo runs. No shell has been
 * at it, so a folder under the home directory is spelled out here. */
static char *config_value(int opt, const char *value) {
	const char *home = getenv("HOME");
	char *copy = NULL;

	if (opt == 'd' && home && *home && value[0] == '~' && (value[1] == '/' || !value[1])) {
		return asprintf(&copy, "%s%s", home, value + 1) < 0 ? NULL : copy;
	}

	return strdup(value);
}

static bool config_setting(struct config *cfg, const char *name, const char *value,
		char *why, size_t len) {
	const struct option *o = options;

	while (o->name && strcmp(o->name, name) != 0) {
		o++;
	}

	if (!o->name) {
		snprintf(why, len, "there is no option called \"%s\"", name);
		return false;
	}

	if (config_refuses(o->val)) {
		snprintf(why, len, "\"%s\" cannot be set here, only on the command line", name);
		return false;
	}

	if (o->has_arg == no_argument) {
		bool on = true;

		if (!conf_bool(value, &on)) {
			snprintf(why, len, "%s is a switch: yes or no, not \"%s\"", name, value);
			return false;
		}

		return apply(cfg, o->val, NULL, on, why, len);
	}

	if (!value || (!*value && o->val != OPT_EXEC)) {
		snprintf(why, len, "%s wants a value", name);
		return false;
	}

	char *kept = config_value(o->val, value);

	if (!kept) {
		snprintf(why, len, "out of memory");
		return false;
	}

	return apply(cfg, o->val, kept, true, why, len);
}

/* Reads the defaults. A file that is not there is only a problem when it
 * was asked for by name. */
static bool config_load(struct config *cfg, const char *path, bool wanted) {
	FILE *fp = fopen(path, "r");
	char line[4096], why[384];
	bool ok = true;

	if (!fp) {
		if (wanted || errno != ENOENT) {
			complain("could not read %s: %s", path, strerror(errno));
			return false;
		}

		return true;
	}

	for (int number = 1; ok && fgets(line, sizeof(line), fp); number++) {
		char *name = NULL, *value = NULL;
		enum conf_line kind = conf_split(line, &name, &value);

		if (kind == CONF_BROKEN) {
			complain("%s, line %d: expected \"name = value\"", path, number);
			ok = false;
		}
		else if (kind == CONF_SETTING && !config_setting(cfg, name, value, why, sizeof(why))) {
			complain("%s, line %d: %s", path, number, why);
			ok = false;
		}
	}

	fclose(fp);
	return ok;
}

/* ------------------------------------------------------------------------
 * Main
 * --------------------------------------------------------------------- */

static bool parse(int argc, char **argv, struct config *cfg, int *status) {
	const char *config = NULL;
	bool no_config = false;
	char why[384];
	int opt;

	*status = EXIT_ERROR;

	/* A first pass over the command line, for what has to be known before
	 * the configuration file is read: which one, and whether this is only
	 * a call for help, which a broken file should not get in the way of. */
	opterr = 0;

	while ((opt = getopt_long(argc, argv, SHORT_OPTIONS, options, NULL)) != -1) {
		switch (opt) {
		case OPT_CONFIG:
			config = optarg;
			no_config = false;
			break;
		case OPT_NO_CONFIG:
			no_config = true;
			break;
		case 'h':
			usage(stdout);
			*status = EXIT_OK;
			return false;
		case 'V':
			puts("jabo " JABO_VERSION);
			*status = EXIT_OK;
			return false;
		default:
			break;
		}
	}

	if (!no_config) {
		char *path = config ? strdup(config) : config_path();
		bool ok = !path || config_load(cfg, path, config != NULL);

		free(path);

		if (!ok) {
			return false;
		}
	}

	/* Whatever format that file asked for, the name given to --file says
	 * more, unless --format is on the command line too. */
	cfg->have_format = false;

	/* And now the command line itself, on top of that. */
	optind = 0;
	opterr = 1;

	while ((opt = getopt_long(argc, argv, SHORT_OPTIONS, options, NULL)) != -1) {
		if (opt == '?') {
			snprintf(complaint, sizeof(complaint), "jabo was started with an option it does not know");
			fputs("Try 'jabo --help'.\n", stderr);
			return false;
		}

		if (!apply(cfg, opt, optarg, true, why, sizeof(why))) {
			complain("--%s", why);
			return false;
		}
	}

	if (optind >= argc) {
		snprintf(complaint, sizeof(complaint), "jabo was started without a mode");
		usage(stderr);
		return false;
	}

	cfg->mode = argv[optind];

	if (optind + 1 < argc) {
		complain("unexpected argument \"%s\"", argv[optind + 1]);
		return false;
	}

	if (!cfg->have_format && cfg->file && !to_stdout(cfg)) {
		image_format_from_path(cfg->file, &cfg->format);
	}

	return true;
}

/* Color mode: one pixel off the frozen screen, handed out as text. There is
 * no file in it, so nothing that is about files applies. */
static int pick_color(const struct config *cfg, int lock) {
	struct region_options opt = {
		.cursor = cfg->cursor,
		.hints = cfg->hints,
		.font = cfg->font,
		.pick = true,
		.color_format = cfg->color_format,
	};

	struct region_pick pick = {0};
	enum region_result r = region_select(&opt, &pick);
	char text[32];

	kwin_close();
	free(pick.output);

	if (r != REGION_OK || !pick.image) {
		image_free(pick.image);
		return r == REGION_CANCELLED ? EXIT_CANCELLED : EXIT_ERROR;
	}

	color_text(pick.image->px[0], cfg->color_format, text, sizeof(text));
	image_free(pick.image);

	puts(text);
	fflush(stdout);

	/* As after a capture: the clipboard's keeper must not take the lock
	 * along with it. */
	if (lock >= 0) {
		close(lock);
	}

	if (!cfg->no_clipboard && !clipboard_offer_text(text)) {
		return EXIT_ERROR;
	}

	if (cfg->notify) {
		notify_send("Colour picked", text, NULL);
	}

	return EXIT_OK;
}

/* Everything but the reporting of how it went. `busy` is set when the
 * failure is only that another jabo is at work. */
static int run(const struct config *cfg_in, bool *busy) {
	struct config cfg = *cfg_in;
	int status = EXIT_ERROR;

	bool is_region = strcmp(cfg.mode, "region") == 0;
	bool is_window = strcmp(cfg.mode, "window") == 0;
	bool is_monitor = strcmp(cfg.mode, "monitor") == 0;
	bool is_all = strcmp(cfg.mode, "all") == 0;
	bool is_color = strcmp(cfg.mode, "color") == 0 || strcmp(cfg.mode, "colour") == 0;

	if (!is_region && !is_window && !is_monitor && !is_all && !is_color) {
		complain("unknown mode \"%s\" (expected region, window, monitor, all or color)", cfg.mode);
		return EXIT_ERROR;
	}

	if (!is_region && (cfg.last || cfg.have_geometry)) {
		complain("--last and --geometry only go with region mode");
		return EXIT_ERROR;
	}

	if (cfg.last && cfg.have_geometry) {
		complain("--last and --geometry cannot be used together");
		return EXIT_ERROR;
	}

	/* Better said now than after a selection has been made for nothing. */
	if (!is_color && !cfg.no_save && to_stdout(&cfg) && isatty(STDOUT_FILENO)) {
		complain("--file - writes the image to standard output, which is a terminal: "
			"pipe it somewhere");
		return EXIT_ERROR;
	}

	int lock = lock_instance();

	if (lock == -1) {
		complain("another jabo is already running");
		*busy = true;
		return EXIT_ERROR;
	}

	if (cfg.wait > 0) {
		struct timespec ts = {
			.tv_sec = (time_t)cfg.wait,
			.tv_nsec = (long)((cfg.wait - (double)(time_t)cfg.wait) * 1e9),
		};

		nanosleep(&ts, NULL);
	}

	struct image *img = NULL;

	if (is_color) {
		return pick_color(&cfg, lock);
	}

	if (is_region && cfg.last) {
		char *output = NULL;
		struct rect r;

		if (last_load(&output, &r)) {
			img = capture_rect(output, r, cfg.cursor);
			free(output);
		}
		else {
			complain("there is no last region yet: select one with \"jabo region\" first");
		}
	}
	else if (is_region && cfg.have_geometry) {
		img = capture_rect(cfg.monitor, cfg.geometry, cfg.cursor);
	}
	else if (is_region) {
		struct region_options opt = {
			.cursor = cfg.cursor,
			.hints = cfg.hints,
			.magnifier = !cfg.no_magnifier,
			.snap = !cfg.no_snap,
			.font = cfg.font,
			.aspect_num = cfg.aspect_num,
			.aspect_den = cfg.aspect_den,
			.fixed_w = cfg.size_w,
			.fixed_h = cfg.size_h,
			.annotate_color_set = cfg.have_annotate_color,
			.annotate_color = cfg.annotate_color,
			.annotate_width = cfg.annotate_width,
		};

		struct region_pick pick = {0};
		enum region_result r = region_select(&opt, &pick);

		if (r == REGION_CANCELLED) {
			kwin_close();
			return EXIT_CANCELLED;
		}

		if (r == REGION_OK && pick.output) {
			last_store(pick.output, pick.rect);
		}

		img = pick.image;
		free(pick.output);
	}
	else if (is_window) {
		img = kwin_capture_window(cfg.cursor, !cfg.no_decoration, cfg.shadow);
	}
	else if (is_monitor) {
		img = kwin_capture_screen(cfg.monitor, cfg.cursor);
	}
	else {
		img = kwin_capture_workspace(cfg.cursor);
	}

	kwin_close();

	if (!img) {
		return EXIT_ERROR;
	}

	/* The clipboard always gets a PNG, whatever the file is. */
	bool want_png = !cfg.no_clipboard || (!cfg.no_save && cfg.format == IMAGE_PNG);
	bool want_other = !cfg.no_save && cfg.format != IMAGE_PNG;
	uint8_t *png = NULL, *other = NULL;
	size_t png_len = 0, other_len = 0;

	bool encoded = (!want_png || image_encode_png(img, &png, &png_len)) &&
		(!want_other || image_encode(img, cfg.format, cfg.quality, &other, &other_len));

	image_free(img);

	if (!encoded) {
		free(png);
		free(other);
		return EXIT_ERROR;
	}

	status = EXIT_OK;

	char *path = NULL;

	if (!cfg.no_save) {
		bool saved = want_other ?
			save(&cfg, other, other_len, &path) : save(&cfg, png, png_len, &path);

		if (!saved) {
			status = EXIT_ERROR;
		}
		else if (path) {
			puts(path);
			fflush(stdout);
		}
	}

	/* The clipboard leaves a process behind that would inherit the lock and
	 * keep it for as long as the image stays on the clipboard. */
	if (lock >= 0) {
		close(lock);
	}

	if (!cfg.no_clipboard && !clipboard_offer_png(png, png_len)) {
		status = EXIT_ERROR;
	}

	if (status == EXIT_OK && cfg.notify) {
		notify_send("Screenshot taken",
			path ? path :
			cfg.no_clipboard ? "Written to standard output" : "Copied to the clipboard", path);
	}

	/* Last, with the lock let go of: the command may take its time, or be
	 * an editor that stays open, and neither should hold up the next
	 * capture. It only runs when there is a file to give it. */
	if (path && cfg.exec && !run_command(cfg.exec, path)) {
		status = EXIT_ERROR;
	}

	free(path);
	free(png);
	free(other);
	return status;
}

int main(int argc, char **argv) {
	struct config cfg = { .quality = DEFAULT_QUALITY };
	int status = EXIT_ERROR;
	bool busy = false;

	if (parse(argc, argv, &cfg, &status)) {
		status = run(&cfg, &busy);
	}

	/* Started from a key, nobody is looking at standard error: a failure
	 * would look like nothing happened at all. Not for a second jabo that
	 * found the first one still at work, which is there to be seen. */
	if (status == EXIT_ERROR && !busy && (cfg.notify || !isatty(STDERR_FILENO))) {
		bool color = cfg.mode && (strcmp(cfg.mode, "color") == 0 || strcmp(cfg.mode, "colour") == 0);

		notify_send(color ? "No colour picked" : "Screenshot failed",
			*complaint ? complaint : "Run jabo from a terminal to see why.", NULL);
	}

	return status;
}
