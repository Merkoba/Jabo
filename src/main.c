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
#include <time.h>
#include <unistd.h>

#include "clipboard.h"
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
};

struct config {
	const char *mode;
	const char *dir;
	const char *file;
	const char *monitor;
	const char *font;
	const char *name;
	double wait;
	bool no_save, no_clipboard;
	bool cursor, shadow, no_decoration, hints;
	bool no_magnifier, no_snap, notify;
	bool last, have_geometry, have_format;
	struct rect geometry;
	enum image_format format;
	int quality;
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
		"\n"
		"Options:\n"
		"  -d, --dir DIR        Save into DIR (default: <Pictures>/Screenshots)\n"
		"  -f, --file FILE      Save to exactly this file instead\n"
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
		"      --shadow         Window mode: include the window's shadow\n"
		"      --no-decoration  Window mode: leave out the title bar and borders\n"
		"      --last           Region mode: capture the last selected region\n"
		"                       again, without asking\n"
		"      --geometry X,Y,WxH\n"
		"                       Region mode: capture this rectangle of the monitor\n"
		"                       (in its own pixels), without asking\n"
		"      --font FAMILY    Region mode: font of the overlay (default: sans-serif)\n"
		"      --hints          Region mode: show the controls at the bottom\n"
		"      --no-magnifier   Region mode: no close-up next to the pointer\n"
		"      --no-snap        Region mode: a click does not select a window\n"
		"  -h, --help           Show this help\n"
		"  -V, --version        Show the version\n"
		"\n"
		"In region mode: drag to draw a rectangle, or click a window to select\n"
		"it, then drag the rectangle or its edges to adjust it. The arrow keys\n"
		"move it by a pixel and with Ctrl resize it; Shift makes that ten.\n"
		"Enter, Ctrl+S or a double click captures, Escape or a right click\n"
		"cancels.\n"
		"\n"
		"The path of the saved file is printed on standard output.\n"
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

/* Returns the path written to, or NULL. */
static char *save(const struct config *cfg, const uint8_t *data, size_t len) {
	char *path = NULL;
	int fd = -1;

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
			return NULL;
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
			return NULL;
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
		return NULL;
	}

	bool ok = write_all(fd, data, len);

	if (close(fd) != 0) {
		ok = false;
	}

	if (!ok) {
		complain("could not write %s: %s", path, strerror(errno));
		free(path);
		return NULL;
	}

	return path;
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
 * Main
 * --------------------------------------------------------------------- */

static bool parse(int argc, char **argv, struct config *cfg, int *status) {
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
		{ "help", no_argument, NULL, 'h' },
		{ "version", no_argument, NULL, 'V' },
		{ 0 },
	};

	int opt;

	while ((opt = getopt_long(argc, argv, "d:f:ncm:pw:hV", options, NULL)) != -1) {
		switch (opt) {
		case 'd':
			cfg->dir = optarg;
			break;
		case 'f':
			cfg->file = optarg;
			break;
		case 'n':
			cfg->no_save = true;
			break;
		case 'c':
			cfg->no_clipboard = true;
			break;
		case 'm':
			cfg->monitor = optarg;
			break;
		case 'p':
			cfg->cursor = true;
			break;
		case 'w': {
			char *end = NULL;
			cfg->wait = strtod(optarg, &end);

			if (end == optarg || *end || cfg->wait < 0 || cfg->wait > 3600) {
				complain("--wait wants a number of seconds, not \"%s\"", optarg);
				*status = EXIT_ERROR;
				return false;
			}

			break;
		}
		case OPT_SHADOW:
			cfg->shadow = true;
			break;
		case OPT_NO_DECORATION:
			cfg->no_decoration = true;
			break;
		case OPT_FONT:
			cfg->font = optarg;
			break;
		case OPT_HINTS:
			cfg->hints = true;
			break;
		case OPT_NO_MAGNIFIER:
			cfg->no_magnifier = true;
			break;
		case OPT_NO_SNAP:
			cfg->no_snap = true;
			break;
		case OPT_LAST:
			cfg->last = true;
			break;
		case OPT_GEOMETRY:
			if (!rect_parse(optarg, &cfg->geometry)) {
				complain("--geometry wants X,Y,WxH, not \"%s\"", optarg);
				*status = EXIT_ERROR;
				return false;
			}

			cfg->have_geometry = true;
			break;
		case OPT_FORMAT:
			if (!image_format_from_name(optarg, &cfg->format)) {
				complain("--format wants png, jpg or webp, not \"%s\"", optarg);
				*status = EXIT_ERROR;
				return false;
			}

			cfg->have_format = true;
			break;
		case OPT_QUALITY: {
			char *end = NULL;
			long quality = strtol(optarg, &end, 10);

			if (end == optarg || *end || quality < 1 || quality > 100) {
				complain("--quality wants a number from 1 to 100, not \"%s\"", optarg);
				*status = EXIT_ERROR;
				return false;
			}

			cfg->quality = (int)quality;
			break;
		}
		case OPT_NAME:
			cfg->name = optarg;
			break;
		case OPT_NOTIFY:
			cfg->notify = true;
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
			snprintf(complaint, sizeof(complaint), "jabo was started with an option it does not know");
			fputs("Try 'jabo --help'.\n", stderr);
			*status = EXIT_ERROR;
			return false;
		}
	}

	if (optind >= argc) {
		snprintf(complaint, sizeof(complaint), "jabo was started without a mode");
		usage(stderr);
		*status = EXIT_ERROR;
		return false;
	}

	cfg->mode = argv[optind];

	if (optind + 1 < argc) {
		complain("unexpected argument \"%s\"", argv[optind + 1]);
		*status = EXIT_ERROR;
		return false;
	}

	/* Without --format, the name of the file says what it should be. */
	if (!cfg->have_format && cfg->file) {
		image_format_from_path(cfg->file, &cfg->format);
	}

	return true;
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

	if (!is_region && !is_window && !is_monitor && !is_all) {
		complain("unknown mode \"%s\" (expected region, window, monitor or all)", cfg.mode);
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
		path = want_other ? save(&cfg, other, other_len) : save(&cfg, png, png_len);

		if (path) {
			puts(path);
			fflush(stdout);
		}
		else {
			status = EXIT_ERROR;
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
			path ? path : "Copied to the clipboard", path);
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
		notify_send("Screenshot failed",
			*complaint ? complaint : "Run jabo from a terminal to see why.", NULL);
	}

	return status;
}
