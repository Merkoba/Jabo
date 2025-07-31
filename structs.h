#ifndef JABO_STRUCTS_H
#define JABO_STRUCTS_H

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

#endif // JABO_STRUCTS_H
