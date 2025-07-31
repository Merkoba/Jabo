#include "common.h"
#include "version.h"
#include "wayland.h"
#include "buffer.h"

long monitor = -1;
char *last_path = NULL;
char *outpath = NULL;
char *filename = "ss_%ld";
int crop_x, crop_y, crop_width, crop_height = 0;

int get_arguments(int argc, char *argv[]) {
	extern const char *version;

	for (int i = 1; i < argc; ++i) {
		if (strcmp(argv[i], "--help") == 0) {
			printf("Usage: %s [--monitor N] [--path DIR] [--name NAME] [--help] [--version]\n", argv[0]);
			printf("  --monitor N   Select monitor number N (1-based)\n");
			printf("  --path DIR    Output directory for screenshot\n");
			printf("  --name NAME   Output filename (without extension)\n");
			printf("  --x      Crop region X coordinate\n");
			printf("  --y      Crop region Y coordinate\n");
			printf("  --width  Crop region width\n");
			printf("  --height Crop region height\n");
			printf("  --help        Show this help message\n");
			printf("  --version     Show version information\n");
			return EXIT_SUCCESS;
		}
		else if (strcmp(argv[i], "--version") == 0) {
			printf("%s\n", version);
			return EXIT_SUCCESS;
		}
	}

	bool matches(const char *name, int i) {
		char arg[128];
		snprintf(arg, sizeof(arg), "--%s", name);
		return (strcmp(argv[i], arg) == 0) && ((i + 1) < argc);
	}

	for (int i = 1; i < argc; ++i) {
		if (matches("monitor", i)) {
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
		else if (matches("path", i)) {
			outpath = argv[i + 1];
			i++;
		}
		else if (matches("name", i)) {
			filename = argv[i + 1];
			i++;
		}
		else if (matches("x", i)) {
			crop_x = atoi(argv[i + 1]);
			i++;
		}
		else if (matches("y", i)) {
			crop_y = atoi(argv[i + 1]);
			i++;
		}
		else if (matches("width", i)) {
			crop_width = atoi(argv[i + 1]);
			i++;
		}
		else if (matches("height", i)) {
			crop_height = atoi(argv[i + 1]);
			i++;
		}
		else {
			fprintf(stderr, "Unknown or incomplete argument: %s\n", argv[i]);
			return EXIT_FAILURE;
		}
	}

	return EXIT_SUCCESS;
}

int main(int argc, char *argv[]) {
	if (get_arguments(argc, argv) != EXIT_SUCCESS) {
		return EXIT_FAILURE;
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
