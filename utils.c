#include "common.h"
#include "utils.h"

extern long monitor;
extern char *last_path;
extern char *outpath;
extern char *filename;
extern int crop_x, crop_y, crop_width, crop_height;
extern char *format;

void save_file(struct joutput *output) {
    int x = crop_x;
    int y = crop_y;
    int w = crop_width;
    int h = crop_height;

    if ((x == 0) && (y == 0) && (w == 0) && (h == 0)) {
        w = output->buffer->width;
        h = output->buffer->height;
    }

    if (w == 0) w = output->buffer->width - x;
    if (h == 0) h = output->buffer->height - y;

    uint32_t *cropped_data = (uint32_t *)output->buffer->data + y * (output->buffer->stride / 4) + x;

    pixman_image_t *image = pixman_image_create_bits(
        PIXMAN_a8r8g8b8,
        w,
        h,
        cropped_data,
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
                written = snprintf(path, sizeof(path), "%s/%s_%d.%s", outpath ? outpath : ".", filename, counter + 1, format);
            }
            else {
                written = snprintf(path, sizeof(path), "%s/%s.%s", outpath ? outpath : ".", filename, format);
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
            if (strcmp(format, "png") == 0) {
                write_to_png_stream(image, fp, 3);
            }
            else if (strcmp(format, "jpg") == 0) {
                write_to_jpeg_stream(image, fp, 85);
            }

            fclose(fp);
            counter++;
        }
        else {
            fprintf(stderr, "Failed to open %s for writing\n", path);
        }

        pixman_image_unref(image);
    }
}

void save_frozen_file(struct joutput *output) {
    // Save from frozen buffer instead of current buffer
    struct jbuffer *buffer_to_use = output->frozen_buffer ? output->frozen_buffer : output->buffer;

    if (!buffer_to_use) {
        fprintf(stderr, "No buffer available for saving\n");
        return;
    }

    int x = crop_x;
    int y = crop_y;
    int w = crop_width;
    int h = crop_height;

    if ((x == 0) && (y == 0) && (w == 0) && (h == 0)) {
        w = buffer_to_use->width;
        h = buffer_to_use->height;
    }

    if (w == 0) w = buffer_to_use->width - x;
    if (h == 0) h = buffer_to_use->height - y;

    uint32_t *cropped_data = (uint32_t *)buffer_to_use->data + y * (buffer_to_use->stride / 4) + x;

    pixman_image_t *image = pixman_image_create_bits(
        PIXMAN_a8r8g8b8,
        w,
        h,
        cropped_data,
        buffer_to_use->stride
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
                written = snprintf(path, sizeof(path), "%s/%s_%d.%s", outpath ? outpath : ".", filename, counter + 1, format);
            }
            else {
                written = snprintf(path, sizeof(path), "%s/%s.%s", outpath ? outpath : ".", filename, format);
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
            if (strcmp(format, "png") == 0) {
                write_to_png_stream(image, fp, 3);
            }
            else if (strcmp(format, "jpg") == 0) {
                write_to_jpeg_stream(image, fp, 85);
            }

            fclose(fp);
            counter++;
        }
        else {
            fprintf(stderr, "Failed to open %s for writing\n", path);
        }

        pixman_image_unref(image);
    }
}