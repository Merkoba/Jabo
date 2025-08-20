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

	// If we have a frozen frame (region selection mode), display it as background
	if (output->has_frozen_frame && output->frozen_buffer && output->frozen_buffer->data) {
		// Create a surface from the frozen frame data
		cairo_surface_t *frozen_surface = cairo_image_surface_create_for_data(
			(unsigned char*)output->frozen_buffer->data,
			CAIRO_FORMAT_ARGB32,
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

			draw_rect(cairo, &b, state->colors.selection);
			cairo_fill(cairo);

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
}