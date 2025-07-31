#include "common.h"
#include "utils.h"

extern long monitor;
extern char *last_path;
extern char *outpath;
extern char *filename;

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