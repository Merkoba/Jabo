#include "common.h"
#include "version.h"
#include "wayland.h"
#include "buffer.h"
#include "utils.h"

long monitor = -1;
char *last_path = NULL;
char *outpath = NULL;
char *filename = "image";
int crop_x, crop_y, crop_width, crop_height = 0;
char *format = "png";
bool region = false;
bool dryrun = false;
bool region_running = true;
bool freeze_mode = false;  // Track if we're capturing for freeze

bool get_arguments(int argc, char *argv[]) {
	extern const char *version;

	void print(const char *name, const char *info) {
		printf("  --%s   %s\n", name, info);
	}

	for (int i = 1; i < argc; ++i) {
		if (strcmp(argv[i], "--help") == 0) {
			printf("Usage: %s [--monitor N] [--path DIR] [--name NAME] [--help] [--version]\n", argv[0]);
			print("monitor N", "Select monitor number N (1-based)");
			print("path DIR", "Output directory for screenshot");
			print("name NAME", "Output filename (without extension)");
			print("x", "Crop region X coordinate");
			print("y", "Crop region Y coordinate");
			print("width", "Crop region width");
			print("height", "Crop region height");
			print("format", "File format (png or jpg)");
			print("region", "Capture a specific region instead of the whole screen");
			print("dryrun", "Simulate the capture without saving the file");
			print("help", "Show this help message");
			print("version", "Show version information");
			return false;
		}
		else if (strcmp(argv[i], "--version") == 0) {
			printf("%s\n", version);
			return false;
		}
	}

	bool used(const char *name, int i) {
		char arg[128];
		snprintf(arg, sizeof(arg), "--%s", name);
		return strcmp(argv[i], arg) == 0;
	}

	bool matches(const char *name, int i) {
		used(name, i) && ((i + 1) < argc);
	}

	int get_int(int i) {
		return atoi(argv[i + 1]);
	}

	long get_long(int i) {
		return strtol(argv[i + 1], NULL, 10);
	}

	char *get_string(int i) {
		return argv[i + 1];
	}

	for (int i = 1; i < argc; ++i) {
		if (matches("monitor", i)) {
			monitor = get_long(i);
			i++;
		}
		else if (matches("path", i)) {
			outpath = get_string(i);
			i++;
		}
		else if (matches("name", i)) {
			filename = get_string(i);
			i++;
		}
		else if (matches("x", i)) {
			crop_x = get_int(i);
			i++;
		}
		else if (matches("y", i)) {
			crop_y = get_int(i);
			i++;
		}
		else if (matches("width", i)) {
			crop_width = get_int(i);
			i++;
		}
		else if (matches("height", i)) {
			crop_height = get_int(i);
			i++;
		}
		else if (matches("format", i)) {
			format = get_string(i);

			if (strcmp(format, "jpeg") == 0) {
				format = "jpg";
			}

			i++;
		}
		else if (used("region", i)) {
			region = true;
		}
		else if (used("dryrun", i)) {
			dryrun = true;
		}
		else {
			fprintf(stderr, "Unknown or incomplete argument: %s\n", argv[i]);
			return false;
		}
	}

	return true;
}

int main(int argc, char *argv[]) {
	if (!get_arguments(argc, argv)) {
		return EXIT_FAILURE;
	}

	struct jstate state = {0};
	wl_list_init(&state.outputs);
	wl_list_init(&state.seats);
	wl_list_init(&state.boxes);

	// Initialize colors for overlay
	state.colors.background = 0x40404040;  // Semi-transparent dark
	state.colors.border = 0xFF0000FF;      // Red border
	state.colors.selection = 0x80008080;   // Semi-transparent selection
	state.colors.choice = 0x80808080;      // Gray for choice boxes
	state.border_weight = 2;
	state.font_family = "sans-serif";
	state.display_dimensions = true;
	state.running = true;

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
		if ((monitor != -1) && ((output_idx + 1) != monitor)) {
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

		if (!region) {
			// Only start screencopy immediately for non-region captures
			output->screencopy_frame = zwlr_screencopy_manager_v1_capture_output(
				state.screencopy_manager, with_cursor, output->wl_output);

			zwlr_screencopy_frame_v1_add_listener(output->screencopy_frame,
				&screencopy_frame_listener, output);

			++n_pending;
		}

		if (monitor != -1) {
			break;
		}

		output_idx++;
	}

	if (region) {
		printf("Region selection mode - capturing initial frame\n");
		freeze_mode = true;
		output_idx = 0;

		// First, capture all outputs to freeze them
		wl_list_for_each(output, &state.outputs, link) {
			if ((monitor != -1) && ((output_idx + 1) != monitor)) {
				output_idx++;
				continue;
			}

			if ((geometry != NULL) && !intersect_box(geometry, &output->logical_geometry)) {
				output_idx++;
				continue;
			}

			// Capture for freezing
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

		// Wait for all freeze captures to complete
		printf("Waiting for freeze captures to complete...\n");
		while (state.n_done < n_pending && wl_display_dispatch(state.display) != -1) {
			// Wait for freeze captures
		}

		printf("Freeze captures completed, setting up overlay\n");
		freeze_mode = false;

		// Reset state for overlay
		state.n_done = 0;
		n_pending = 0;
		output_idx = 0;

		// Now set up overlay surfaces
		wl_list_for_each(output, &state.outputs, link) {
			if ((monitor != -1) && ((output_idx + 1) != monitor)) {
				output_idx++;
				continue;
			}

			if ((geometry != NULL) && !intersect_box(geometry, &output->logical_geometry)) {
				output_idx++;
				continue;
			}

			printf("Preparing overlay for output\n");
			output->surface = wl_compositor_create_surface(state.compositor);

			output->layer_surface = zwlr_layer_shell_v1_get_layer_surface(
				state.layer_shell, output->surface, output->wl_output,
				ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "selection");

			zwlr_layer_surface_v1_add_listener(output->layer_surface,
			&layer_surface_listener, output);

			// Configure the layer surface to cover the entire screen
			zwlr_layer_surface_v1_set_anchor(output->layer_surface,
				ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
				ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
				ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT |
				ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM);

			zwlr_layer_surface_v1_set_keyboard_interactivity(output->layer_surface, true);
			zwlr_layer_surface_v1_set_exclusive_zone(output->layer_surface, -1);

			wl_surface_commit(output->surface);

			if (monitor != -1) {
				break;
			}

			output_idx++;
		}
	}

	bool done = false;

	if (region) {
		printf("Region selection mode - Press Escape to cancel\n");
		region_running = true;

		// For region selection, we need to wait for user input, not just screencopy completion
		int loop_count = 0;

		while (region_running && wl_display_dispatch(state.display) != -1) {
			loop_count++;

			if (loop_count > 100) {
				printf("Still in region selection loop...\n");
				loop_count = 0;
			}
			// region_running will be set to false when user presses Escape or completes selection
		}

		printf("Exited region selection loop, region_running=%s\n", region_running ? "true" : "false");

		// After region selection, trigger screencopy if selection was made
		if (crop_width > 0 && crop_height > 0) {
			printf("Selected region: %dx%d at (%d,%d)\n", crop_width, crop_height, crop_x, crop_y);

			// First, destroy all overlay layer surfaces to hide them before capturing
			wl_list_for_each(output, &state.outputs, link) {
				if (output->layer_surface) {
					zwlr_layer_surface_v1_destroy(output->layer_surface);
					output->layer_surface = NULL;
				}

				if (output->surface) {
					wl_surface_destroy(output->surface);
					output->surface = NULL;
				}
			}

			// Wait a moment for the compositor to process the surface destruction
			wl_display_roundtrip(state.display);

			// Find the output where the selection was made (largest intersection)
			struct joutput *selected_output = NULL;
			int best_area = 0;
			struct jbox sel_box = { .x = crop_x, .y = crop_y, .width = crop_width, .height = crop_height };

			wl_list_for_each(output, &state.outputs, link) {
				int ox1 = output->logical_geometry.x;
				int oy1 = output->logical_geometry.y;
				int ox2 = ox1 + output->logical_geometry.width;
				int oy2 = oy1 + output->logical_geometry.height;
				int sx1 = sel_box.x;
				int sy1 = sel_box.y;
				int sx2 = sx1 + sel_box.width;
				int sy2 = sy1 + sel_box.height;
				int ix1 = max(ox1, sx1);
				int iy1 = max(oy1, sy1);
				int ix2 = min(ox2, sx2);
				int iy2 = min(oy2, sy2);

				if (ix2 > ix1 && iy2 > iy1) {
					int area = (ix2 - ix1) * (iy2 - iy1);

					if (area > best_area) {
						best_area = area;
						selected_output = output;
					}
				}
			}

			if (!selected_output) {
				fprintf(stderr, "Could not determine output for selected region; aborting.\n");
				return EXIT_FAILURE;
			}

			// Save from frozen buffer instead of capturing again
			if (!dryrun) {
				printf("Saving from frozen buffer...\n");
				save_frozen_file(selected_output);
			}

			done = true;
		}
		else {
			printf("No region selected, exiting\n");
			done = true;
		}
	}
	else {
		// For full screen capture, wait for screencopy to complete
		while (!done && wl_display_dispatch(state.display) != -1) {
			done = (state.n_done == n_pending);
		}
	}

	// Cleanup

	struct joutput *output_tmp;

	wl_list_for_each_safe(output, output_tmp, &state.outputs, link) {
		wl_list_remove(&output->link);

		if (output->screencopy_frame != NULL) {
			zwlr_screencopy_frame_v1_destroy(output->screencopy_frame);
		}

		destroy_buffer(output->buffer);

		// Clean up frozen buffer if it exists
		if (output->frozen_buffer) {
			destroy_buffer(output->frozen_buffer);
		}

		if (output->layer_surface != NULL) {
			zwlr_layer_surface_v1_destroy(output->layer_surface);
		}

		if (output->surface != NULL) {
			wl_surface_destroy(output->surface);
		}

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
