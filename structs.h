#ifndef JABO_STRUCTS_H
#define JABO_STRUCTS_H

#include "pool-buffer.h"

struct jbox {
    int32_t x, y;
    int32_t width, height;
    char *label;
    struct wl_list link;
};

struct jstate {
    struct wl_display *display;
    struct wl_registry *registry;
    struct wl_shm *shm;
    struct zwlr_screencopy_manager_v1 *screencopy_manager;
    struct zwlr_layer_shell_v1 *layer_shell;
    struct zxdg_output_manager_v1 *xdg_output_manager;
    struct wl_list outputs;
    size_t n_done;
    struct wl_list boxes;
    struct wl_list seats;
    uint32_t border_weight;
    bool display_dimensions;
    const char *font_family;
    struct wl_compositor *compositor;
    bool restrict_selection;
    bool fixed_aspect_ratio;
	double aspect_ratio;
    struct wp_cursor_shape_manager_v1 *cursor_shape_manager;
    bool single_point;
    struct jbox result;
    bool running;
    bool edit_anchor;

	struct {
		uint32_t background;
		uint32_t border;
		uint32_t selection;
		uint32_t choice;
	} colors;
};

struct jabout {
    struct jabout_state *state;
    struct wl_output *wl_output;
    struct jabout_buffer *buffer;
    struct zwlr_screencopy_frame_v1 *screencopy_frame;
};

bool parse_box(struct jbox *box, const char *str);
bool is_empty_box(struct jbox *box);
bool intersect_box(struct jbox *a, struct jbox *b);
bool box_intersect(const struct jbox *a, const struct jbox *b);
int max(int a, int b);
int min(int a, int b);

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
    struct zwlr_layer_surface_v1 *layer_surface;
    uint32_t screencopy_frame_flags;
    enum wl_output_transform transform;
    struct wl_surface *surface;
    bool configured;
    int32_t width, height;
    bool dirty;
    struct pool_buffer buffers[2];
    struct pool_buffer *current_buffer;
    struct wl_callback *frame_callback;
    struct wl_cursor_theme *cursor_theme;
    struct wl_cursor_image *cursor_image;
    // Frozen frame for region selection
    struct jbuffer *frozen_buffer;
    bool has_frozen_frame;
};

struct jselection {
	struct joutput *current_output;
	int32_t x, y;
	int32_t anchor_x, anchor_y;
	struct jbox selection;
	bool has_selection;
};

struct jseat {
	struct wl_surface *cursor_surface;
	struct jstate *state;
	struct wl_seat *wl_seat;
	struct wl_list link;

	// keyboard:
	struct wl_keyboard *wl_keyboard;

	//selection (pointer/touch):

	struct jselection pointer_selection;
	struct jselection touch_selection;

	// pointer:
	struct wl_pointer *wl_pointer;
	enum wl_pointer_button_state button_state;

	// keymap:
	struct xkb_keymap *xkb_keymap;
	struct xkb_state *xkb_state;

	// touch:
	struct wl_touch *wl_touch;
  	int32_t touch_id;
};

static inline struct jselection *jseat_current_selection(struct jseat *seat) {
	return seat->touch_selection.has_selection ?
		&seat->touch_selection :
		&seat->pointer_selection;
}

#endif // JABO_STRUCTS_H
