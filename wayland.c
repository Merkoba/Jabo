#include "wayland.h"

extern long monitor;
extern char *last_path;
extern char *outpath;
extern char *filename;

void output_handle_geometry(void *data, struct wl_output *wl_output,
		int32_t x, int32_t y, int32_t physical_width, int32_t physical_height,
		int32_t subpixel, const char *make, const char *model,
		int32_t transform) {
	struct joutput *output = data;

	output->geometry.x = x;
	output->geometry.y = y;
	output->transform = transform;
}

void output_handle_mode(void *data, struct wl_output *wl_output,
		uint32_t flags, int32_t width, int32_t height, int32_t refresh) {
	struct joutput *output = data;

	if ((flags & WL_OUTPUT_MODE_CURRENT) != 0) {
		output->geometry.width = width;
		output->geometry.height = height;
	}
}

void output_handle_done(void *data, struct wl_output *wl_output) {
	// Na ah
}

void output_handle_scale(void *data, struct wl_output *wl_output,
		int32_t factor) {
	struct joutput *output = data;
	output->scale = factor;
}

const struct wl_output_listener output_listener = {
	.geometry = output_handle_geometry,
	.mode = output_handle_mode,
	.done = output_handle_done,
	.scale = output_handle_scale,
};

void handle_global(void *data, struct wl_registry *registry,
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

void handle_global_remove(void *data, struct wl_registry *registry,
		uint32_t name) {
	// re moves
}

const struct wl_registry_listener registry_listener = {
	.global = handle_global,
	.global_remove = handle_global_remove,
};

void screencopy_frame_handle_buffer(void *data,
		struct zwlr_screencopy_frame_v1 *frame, uint32_t format, uint32_t width,
		uint32_t height, uint32_t stride) {
	struct joutput *output = data;

	output->buffer =
		create_buffer(output->state->shm, format, width, height, stride);

	if (output->buffer == NULL) {
		exit(EXIT_FAILURE);
	}

	zwlr_screencopy_frame_v1_copy(frame, output->buffer->wl_buffer);
}

void screencopy_frame_handle_flags(void *data,
		struct zwlr_screencopy_frame_v1 *frame, uint32_t flags) {
	struct joutput *output = data;
	output->screencopy_frame_flags = flags;
}

void screencopy_frame_handle_ready(void *data,
		struct zwlr_screencopy_frame_v1 *frame, uint32_t tv_sec_hi,
		uint32_t tv_sec_lo, uint32_t tv_nsec) {
	struct joutput *output = data;
	++output->state->n_done;

	if (output->buffer && output->buffer->data) {
        save_file(output);
	}
}

void screencopy_frame_handle_failed(void *data,
		struct zwlr_screencopy_frame_v1 *frame) {
	struct joutput *output = data;
	exit(EXIT_FAILURE);
}

const struct zwlr_screencopy_frame_v1_listener screencopy_frame_listener = {
	.buffer = screencopy_frame_handle_buffer,
	.flags = screencopy_frame_handle_flags,
	.ready = screencopy_frame_handle_ready,
	.failed = screencopy_frame_handle_failed,
};

void save_file(struct joutput *output) {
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