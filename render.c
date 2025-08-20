#include <cairo/cairo.h>
#include <stdio.h>
#include <stdlib.h>

#include "pool-buffer.h"
#include "buffer.h"
#include "render.h"
#include "structs.h"

static void set_source_u32(cairo_t *cairo, uint32_t color) {
	cairo_set_source_rgba(cairo, (color >> (3 * 8) & 0xFF) / 255.0,
		(color >> (2 * 8) & 0xFF) / 255.0,
		(color >> (1 * 8) & 0xFF) / 255.0,
		(color >> (0 * 8) & 0xFF) / 255.0);
}

static cairo_format_t wayland_format_to_cairo_format(enum wl_shm_format format) {
	switch (format) {
	case WL_SHM_FORMAT_ARGB8888:
		return CAIRO_FORMAT_ARGB32;
	case WL_SHM_FORMAT_XRGB8888:
		return CAIRO_FORMAT_RGB24;
	case WL_SHM_FORMAT_RGBA8888:
		// Cairo doesn't have a direct RGBA format, we'll need to handle this differently
		return CAIRO_FORMAT_ARGB32;
	case WL_SHM_FORMAT_RGBX8888:
		return CAIRO_FORMAT_RGB24;
	case 0x34324258: // XB24 / WL_SHM_FORMAT_XBGR8888
		return CAIRO_FORMAT_RGB24;
	default:
		// Default to RGB24 for unknown formats
		return CAIRO_FORMAT_RGB24;
	}
}

static void draw_rect(cairo_t *cairo, struct jbox *box, uint32_t color) {
	set_source_u32(cairo, color);
	cairo_rectangle(cairo, box->x, box->y,
			box->width, box->height);
}

static void box_layout_to_output(struct jbox *box, struct joutput *output) {
	box->x -= output->logical_geometry.x;
	box->y -= output->logical_geometry.y;
}

void render(struct joutput *output) {
	struct jstate *state = output->state;
	struct pool_buffer *buffer = output->current_buffer;
	cairo_t *cairo = buffer->cairo;

	// Clear
	cairo_set_operator(cairo, CAIRO_OPERATOR_SOURCE);

	// Store the display data for later use in selection rendering
	void *frozen_display_data = NULL;
	bool need_cleanup = false;

	// If we have a frozen frame (region selection mode), display it as background
	if (output->has_frozen_frame && output->frozen_buffer && output->frozen_buffer->data) {
		// Get the proper Cairo format for the frozen buffer
		cairo_format_t cairo_format = wayland_format_to_cairo_format(output->frozen_buffer->format);
		
		// For some formats, we might need to convert the pixel data
		void *display_data = output->frozen_buffer->data;
		bool need_conversion = false;
		
		// Check if we need to convert pixel formats
		if (output->frozen_buffer->format == WL_SHM_FORMAT_RGBA8888 || 
		    output->frozen_buffer->format == 0x34324258) { // XB24 / XBGR8888
			need_conversion = true;
		}
		
		if (need_conversion) {
			// Convert pixel data for Cairo
			int pixel_count = output->frozen_buffer->width * output->frozen_buffer->height;
			uint32_t *src = (uint32_t *)output->frozen_buffer->data;
			uint32_t *converted_data = malloc(pixel_count * 4);
			
			if (converted_data) {
				for (int i = 0; i < pixel_count; i++) {
					uint32_t pixel = src[i];
					
					if (output->frozen_buffer->format == 0x34324258) { // XB24 / XBGR8888
						// Convert XBGR to XRGB (swap red and blue channels)
						uint32_t x = (pixel >> 24) & 0xFF; // unused
						uint32_t b = (pixel >> 16) & 0xFF; // blue
						uint32_t g = (pixel >> 8) & 0xFF;  // green  
						uint32_t r = pixel & 0xFF;         // red
						converted_data[i] = (x << 24) | (r << 16) | (g << 8) | b;
					} else if (output->frozen_buffer->format == WL_SHM_FORMAT_RGBA8888) {
						// Convert RGBA to ARGB for Cairo
						uint32_t r = (pixel >> 24) & 0xFF;
						uint32_t g = (pixel >> 16) & 0xFF;
						uint32_t b = (pixel >> 8) & 0xFF;
						uint32_t a = pixel & 0xFF;
						converted_data[i] = (a << 24) | (r << 16) | (g << 8) | b;
					}
				}
				display_data = converted_data;
				need_cleanup = true;
			}
		}
		
		// Store for later use
		frozen_display_data = display_data;
		
		// Create a surface from the frozen frame data
		cairo_surface_t *frozen_surface = cairo_image_surface_create_for_data(
			(unsigned char*)display_data,
			cairo_format,
			output->frozen_buffer->width,
			output->frozen_buffer->height,
			output->frozen_buffer->stride);

		if (frozen_surface) {
			// Draw the frozen frame
			cairo_set_source_surface(cairo, frozen_surface, 0, 0);
			cairo_paint(cairo);
			cairo_surface_destroy(frozen_surface);
		} else {
			// Fallback to background color if surface creation fails
			set_source_u32(cairo, state->colors.background);
			cairo_paint(cairo);
		}
	} else {
		// Normal background for non-region mode
		set_source_u32(cairo, state->colors.background);
		cairo_paint(cairo);
	}

	// Draw option boxes from input
	struct jbox *choice_box;

	wl_list_for_each(choice_box, &state->boxes, link) {
		if (box_intersect(&output->logical_geometry,
					choice_box)) {
			struct jbox b = *choice_box;
			box_layout_to_output(&b, output);
			draw_rect(cairo, &b, state->colors.choice);
			cairo_fill(cairo);
		}
	}

	struct jseat *seat;

	// Check if seats list is initialized and not empty
	if (!wl_list_empty(&state->seats)) {
		wl_list_for_each(seat, &state->seats, link) {
			struct jselection *current_selection =
				jseat_current_selection(seat);

			if (!current_selection->has_selection) {
				continue;
			}

			if (!box_intersect(&output->logical_geometry,
				&current_selection->selection)) {
				continue;
			}
			struct jbox b = current_selection->selection;
			box_layout_to_output(&b, output);

			// If we have frozen frame data, render the frozen content in the selection area
			// but make it slightly highlighted to show it's selected
			if (frozen_display_data && output->frozen_buffer) {
				// Draw the frozen frame content in the selection area with slight highlight
				uint32_t *frozen_pixels = (uint32_t*)frozen_display_data;
				int frozen_stride_pixels = output->frozen_buffer->stride / 4;
				
				// Calculate source coordinates in the frozen frame
				int sel_x = current_selection->selection.x - output->logical_geometry.x;
				int sel_y = current_selection->selection.y - output->logical_geometry.y;
				
				// Create a subsurface for the selection area
				if (sel_x >= 0 && sel_y >= 0 && 
				    sel_x < output->frozen_buffer->width &&
				    sel_y < output->frozen_buffer->height) {
					
					// Calculate actual dimensions to copy (handle bounds)
					int copy_width = min(b.width, output->frozen_buffer->width - sel_x);
					int copy_height = min(b.height, output->frozen_buffer->height - sel_y);
					
					// Create selection surface data with slight highlight
					uint32_t *selection_data = malloc(copy_width * copy_height * 4);
					if (selection_data) {
						for (int y = 0; y < copy_height; y++) {
							for (int x = 0; x < copy_width; x++) {
								if (sel_y + y < output->frozen_buffer->height && 
								    sel_x + x < output->frozen_buffer->width) {
									uint32_t pixel = frozen_pixels[(sel_y + y) * frozen_stride_pixels + (sel_x + x)];
									
									// Add slight highlight by increasing brightness
									uint32_t r = ((pixel >> 16) & 0xFF);
									uint32_t g = ((pixel >> 8) & 0xFF);
									uint32_t b = (pixel & 0xFF);
									
									// Increase brightness by 20%
									r = min(255, r + (r * 20 / 100));
									g = min(255, g + (g * 20 / 100));
									b = min(255, b + (b * 20 / 100));
									
									selection_data[y * copy_width + x] = (0xFF << 24) | (r << 16) | (g << 8) | b;
								}
							}
						}
						
						// Create surface and draw it
						cairo_surface_t *selection_surface = cairo_image_surface_create_for_data(
							(unsigned char*)selection_data,
							CAIRO_FORMAT_RGB24,
							copy_width, copy_height,
							copy_width * 4);
						
						if (selection_surface) {
							cairo_set_source_surface(cairo, selection_surface, b.x, b.y);
							cairo_rectangle(cairo, b.x, b.y, copy_width, copy_height);
							cairo_fill(cairo);
							cairo_surface_destroy(selection_surface);
						}
						
						free(selection_data);
					}
				}
			} else {
				// Fallback: fill with selection color
				draw_rect(cairo, &b, state->colors.selection);
				cairo_fill(cairo);
			}

			// Draw border
			cairo_set_line_width(cairo, state->border_weight);
			draw_rect(cairo, &b, state->colors.border);
			cairo_stroke(cairo);

			if (state->display_dimensions) {
				cairo_select_font_face(cairo, state->font_family,
						       CAIRO_FONT_SLANT_NORMAL,
						       CAIRO_FONT_WEIGHT_NORMAL);
				cairo_set_font_size(cairo, 14);
				set_source_u32(cairo, state->colors.border);
				// buffer of 12 can hold selections up to 99999x99999
				char dimensions[12];
				snprintf(dimensions, sizeof(dimensions), "%ix%i",
					 b.width, b.height);
				cairo_move_to(cairo, b.x + b.width + 10,
					      b.y + b.height + 20);
				cairo_show_text(cairo, dimensions);
			}
		}
	}
	
	// Clean up converted data if we allocated it
	if (need_cleanup && frozen_display_data != output->frozen_buffer->data) {
		free(frozen_display_data);
	}
}