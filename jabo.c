#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <wayland-client.h>
#include <wayland-client-protocol.h>

#include "box.h"
#include "buffer.h"
#include "write_png.h"
#include "wlr-screencopy-unstable-v1-client-protocol.h"
#include "xdg-output-unstable-v1-client-protocol.h"

char *last_path = NULL;
char *outpath = NULL;
char *filename = "ss_%ld";

void debug(const char *msg) {
	fprintf(stderr, "%s\n", msg);
}

struct jstate {
	struct wl_display *display;
	struct wl_registry *registry;
	struct wl_shm *shm;
	struct zwlr_screencopy_manager_v1 *screencopy_manager;
	struct zxdg_output_manager_v1 *xdg_output_manager;
	struct wl_list outputs;
	size_t n_done;
};

struct jabout {
	struct jabout_state *state;
	struct wl_output *wl_output;
	struct jabout_buffer *buffer;
	struct zwlr_screencopy_frame_v1 *screencopy_frame;
};

struct jbox {
	int32_t x, y;
	int32_t width, height;
};

bool parse_box(struct jbox *box, const char *str);
bool is_empty_box(struct jbox *box);
bool intersect_box(struct jbox *a, struct jbox *b);

struct joutput {
	struct jstate *state;
	struct wl_output *wl_output;
	struct zxdg_output_v1 *xdg_output;
	struct wl_list link;
	struct jbox geometry;
	int32_t scale;
	struct jbox logical_geometry;
	double logical_scale;
	struct jbuffer *buffer;
	struct zwlr_screencopy_frame_v1 *screencopy_frame;
	uint32_t screencopy_frame_flags;
	enum wl_output_transform transform;
};

static void output_handle_geometry(void *data, struct wl_output *wl_output,
		int32_t x, int32_t y, int32_t physical_width, int32_t physical_height,
		int32_t subpixel, const char *make, const char *model,
		int32_t transform) {
	struct joutput *output = data;

	output->geometry.x = x;
	output->geometry.y = y;
	output->transform = transform;
}

static void output_handle_mode(void *data, struct wl_output *wl_output,
		uint32_t flags, int32_t width, int32_t height, int32_t refresh) {
	struct joutput *output = data;

	if ((flags & WL_OUTPUT_MODE_CURRENT) != 0) {
		output->geometry.width = width;
		output->geometry.height = height;
	}
}

static void output_handle_done(void *data, struct wl_output *wl_output) {
	// Na ah
}

static void output_handle_scale(void *data, struct wl_output *wl_output,
		int32_t factor) {
	struct joutput *output = data;
	output->scale = factor;
}

static const struct wl_output_listener output_listener = {
	.geometry = output_handle_geometry,
	.mode = output_handle_mode,
	.done = output_handle_done,
	.scale = output_handle_scale,
};

static void handle_global(void *data, struct wl_registry *registry,
		uint32_t name, const char *interface, uint32_t version) {
	struct jstate *state = data;

	if (strcmp(interface, wl_shm_interface.name) == 0) {
		state->shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
	}
	else if (strcmp(interface, zxdg_output_manager_v1_interface.name) == 0) {
		uint32_t bind_version = (version > 2) ? 2 : version;

		state->xdg_output_manager = wl_registry_bind(registry, name,
			&zxdg_output_manager_v1_interface, bind_version);
	}
	else if (strcmp(interface, wl_output_interface.name) == 0) {
		struct joutput *output = calloc(1, sizeof(struct joutput));

		output->state = state;
		output->scale = 1;

		output->wl_output =  wl_registry_bind(registry, name,
			&wl_output_interface, 3);

		wl_output_add_listener(output->wl_output, &output_listener, output);
		wl_list_insert(&state->outputs, &output->link);
	}
	else if (strcmp(interface, zwlr_screencopy_manager_v1_interface.name) == 0) {
		state->screencopy_manager = wl_registry_bind(registry, name,
			&zwlr_screencopy_manager_v1_interface, 1);
	}
}

static void handle_global_remove(void *data, struct wl_registry *registry,
		uint32_t name) {
	// re moves
}

static const struct wl_registry_listener registry_listener = {
	.global = handle_global,
	.global_remove = handle_global_remove,
};

static void screencopy_frame_handle_buffer(void *data,
		struct zwlr_screencopy_frame_v1 *frame, uint32_t format, uint32_t width,
		uint32_t height, uint32_t stride) {
	struct joutput *output = data;

	output->buffer =
		create_buffer(output->state->shm, format, width, height, stride);

	if (output->buffer == NULL) {
		debug("Failed to create buffer");
		exit(EXIT_FAILURE);
	}

	zwlr_screencopy_frame_v1_copy(frame, output->buffer->wl_buffer);
}

static void screencopy_frame_handle_flags(void *data,
		struct zwlr_screencopy_frame_v1 *frame, uint32_t flags) {
	struct joutput *output = data;
	output->screencopy_frame_flags = flags;
}

static void screencopy_frame_handle_ready(void *data,
		struct zwlr_screencopy_frame_v1 *frame, uint32_t tv_sec_hi,
		uint32_t tv_sec_lo, uint32_t tv_nsec) {
	struct joutput *output = data;
	++output->state->n_done;

	if (output->buffer && output->buffer->data) {
			pixman_image_t *image = pixman_image_create_bits(
				PIXMAN_a8r8g8b8,
				output->buffer->width,
				output->buffer->height,
				(uint32_t *)output->buffer->data,
				output->buffer->stride
			);

		if (image) {
			static int counter = 0;
			char path[512];
			time_t now = time(NULL);
			const char *home = getenv("HOME");
			int written = 0;
			FILE *fp = NULL;

			do {
			   if (counter > 0) {
					written = snprintf(path, sizeof(path), "%s/%s_%d.png", outpath ? outpath : ".", filename, counter + 1);
			   }
			   else {
					written = snprintf(path, sizeof(path), "%s/%s.png", outpath ? outpath : ".", filename);
			   }

				if (written < 0 || written >= (int)sizeof(path)) {
					fprintf(stderr, "Path too long for screenshot file!\n");
					break;
				}

				if (last_path) free(last_path);
				last_path = strdup(path);
				fp = fopen(path, "rb");

				if (fp) {
					fclose(fp);
					counter++;
				}
				else {
					break;
				}
			} while (1);

			fp = fopen(path, "wb");

			if (fp) {
				write_to_png_stream(image, fp, 3);
				fclose(fp);
				counter++;
			}
			else {
				fprintf(stderr, "Failed to open %s for writing\n", path);
			}

			pixman_image_unref(image);
		}
	}
}

static void screencopy_frame_handle_failed(void *data,
		struct zwlr_screencopy_frame_v1 *frame) {
	struct joutput *output = data;
	exit(EXIT_FAILURE);
}

static const struct zwlr_screencopy_frame_v1_listener screencopy_frame_listener = {
	.buffer = screencopy_frame_handle_buffer,
	.flags = screencopy_frame_handle_flags,
	.ready = screencopy_frame_handle_ready,
	.failed = screencopy_frame_handle_failed,
};

// -------------------

int main(int argc, char *argv[]) {
	long monitor = -1;

	for (int i = 1; i < argc; ++i) {
		if (strcmp(argv[i], "--monitor") == 0 && i + 1 < argc) {
			char *endptr = NULL;
			long val = strtol(argv[i + 1], &endptr, 10);

			if ((*endptr == '\0') && (val > 0)) {
				monitor = (int)val - 1;
				i++;
			}
			else {
				fprintf(stderr, "Invalid monitor number: %s\n", argv[i + 1]);
				return EXIT_FAILURE;
			}
		}
		else if (strcmp(argv[i], "--path") == 0 && i + 1 < argc) {
			outpath = argv[i + 1];
			i++;
		}
		else if (strcmp(argv[i], "--name") == 0 && i + 1 < argc) {
			filename = argv[i + 1];
			i++;
		}
		else {
			fprintf(stderr, "Unknown or incomplete argument: %s\n", argv[i]);
			return EXIT_FAILURE;
		}
	}

	struct jstate state = {0};
	wl_list_init(&state.outputs);
	state.display = wl_display_connect(NULL);
	state.registry = wl_display_get_registry(state.display);
	wl_registry_add_listener(state.registry, &registry_listener, &state);
	wl_display_roundtrip(state.display);

	size_t n_pending = 0;
	struct joutput *output;
	struct jbox *geometry = NULL;
	bool use_greatest_scale = true;
	double scale = 1.0;
	bool with_cursor = false;
	int output_idx = 0;

	wl_list_for_each(output, &state.outputs, link) {
		if (monitor != -1 && output_idx != monitor) {
			output_idx++;
			continue;
		}

		if ((geometry != NULL) && !intersect_box(geometry, &output->logical_geometry)) {
			output_idx++;
			continue;
		}

		if (use_greatest_scale && output->logical_scale > scale) {
			scale = output->logical_scale;
		}

		output->screencopy_frame = zwlr_screencopy_manager_v1_capture_output(
			state.screencopy_manager, with_cursor, output->wl_output);

		zwlr_screencopy_frame_v1_add_listener(output->screencopy_frame,
			&screencopy_frame_listener, output);

		++n_pending;

		if (monitor != -1) {
			break;
		}
		output_idx++;
	}

	bool done = false;

	while (!done && wl_display_dispatch(state.display) != -1) {
		done = (state.n_done == n_pending);
	}

	// Cleanup

	struct joutput *output_tmp;

	wl_list_for_each_safe(output, output_tmp, &state.outputs, link) {
		wl_list_remove(&output->link);

		if (output->screencopy_frame != NULL) {
			zwlr_screencopy_frame_v1_destroy(output->screencopy_frame);
		}

		destroy_buffer(output->buffer);

		if (output->xdg_output != NULL) {
			zxdg_output_v1_destroy(output->xdg_output);
		}

		wl_output_release(output->wl_output);
		free(output);
	}

	if (state.screencopy_manager != NULL) {
		zwlr_screencopy_manager_v1_destroy(state.screencopy_manager);
	}

	if (state.xdg_output_manager != NULL) {
		zxdg_output_manager_v1_destroy(state.xdg_output_manager);
	}

	if (state.shm != NULL) {
		wl_shm_destroy(state.shm);
	}

	if (state.registry != NULL) {
		wl_registry_destroy(state.registry);
	}

	if (state.display != NULL) {
		wl_display_disconnect(state.display);
	}

	if (last_path) {
		printf("%s\n", last_path);
	}
	else {
		printf("NULL\n");
	}

	return EXIT_SUCCESS;
}
