#define _GNU_SOURCE
#include "orbit.h"
#include "nopenos/roots.h"

#include <fcntl.h>
#include <linux/openat2.h>
#include <limits.h>
#include <setjmp.h>
#include <stdio.h>
#include <jpeglib.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#define WALLPAPER_MAX_BYTES (32u * 1024u * 1024u)
#define WALLPAPER_MAX_DIMENSION 4096u

struct wallpaper_decode {
    struct jpeg_decompress_struct decoder;
    struct jpeg_error_mgr errors;
    jmp_buf failure;
    uint8_t *pixels;
};

static void jpeg_failure(j_common_ptr decoder)
{
    struct wallpaper_decode *image = decoder->client_data;
    longjmp(image->failure, 1);
}

static VkResult read_wallpaper(orbit_host *host, FILE *file, struct wallpaper_decode *image)
{
    if (setjmp(image->failure))
        return VK_ERROR_FORMAT_NOT_SUPPORTED;
    struct jpeg_decompress_struct *decoder = &image->decoder;
    decoder->err = jpeg_std_error(&image->errors);
    decoder->err->error_exit = jpeg_failure;
    decoder->client_data = image;
    jpeg_create_decompress(decoder);
    jpeg_stdio_src(decoder, file);
    if (jpeg_read_header(decoder, TRUE) != JPEG_HEADER_OK || !decoder->image_width || !decoder->image_height ||
        decoder->image_width > WALLPAPER_MAX_DIMENSION || decoder->image_height > WALLPAPER_MAX_DIMENSION)
        return VK_ERROR_FORMAT_NOT_SUPPORTED;

    decoder->out_color_space = JCS_EXT_RGBA;
    jpeg_start_decompress(decoder);
    const uint32_t width = decoder->output_width, height = decoder->output_height;
    image->pixels = malloc((size_t)width * height * 4);
    if (!image->pixels)
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    while (decoder->output_scanline < height) {
        JSAMPROW row = image->pixels + (size_t)decoder->output_scanline * width * 4;
        if (jpeg_read_scanlines(decoder, &row, 1) != 1)
            return VK_ERROR_FORMAT_NOT_SUPPORTED;
    }
    jpeg_finish_decompress(decoder);
    if (decoder->err->num_warnings)
        return VK_ERROR_FORMAT_NOT_SUPPORTED;
    VkResult status = nui_vk_load_wallpaper(host->vk, width, height, image->pixels);
    if (status == VK_SUCCESS) {
        host->canvas.wallpaper_width = width;
        host->canvas.wallpaper_height = height;
    }
    return status;
}

static int open_custom(const char *path)
{
    static const char prefix[] = KABUK_ROOT "/";
    if (strncmp(path, prefix, sizeof(prefix) - 1))
        return -1;
    int root = open(KABUK_ROOT, O_PATH | O_DIRECTORY | O_CLOEXEC);
    if (root < 0)
        return -1;
    const struct open_how how = {
        .flags = O_RDONLY | O_CLOEXEC | O_NONBLOCK,
        .resolve = RESOLVE_BENEATH | RESOLVE_NO_MAGICLINKS
    };
    int fd = (int)syscall(SYS_openat2, root, path + sizeof(prefix) - 1, &how, sizeof(how));
    close(root);
    return fd;
}

static void try_wallpaper(orbit_host *host, const char *path, int custom)
{
    int fd = custom ? open_custom(path) : open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0)
        return;
    struct stat info;
    FILE *file = NULL;
    if (!fstat(fd, &info) && S_ISREG(info.st_mode) && info.st_size > 0 && info.st_size <= WALLPAPER_MAX_BYTES)
        file = fdopen(fd, "rb");
    if (!file) {
        close(fd);
        return;
    }
    struct wallpaper_decode *image = calloc(1, sizeof(*image));
    if (image) {
        if (read_wallpaper(host, file, image) == VK_SUCCESS) {
            host->canvas.wallpaper_system = !custom;
            fprintf(stderr, "nopenium-orbit: wallpaper %ux%u (%s)\n",
                    host->canvas.wallpaper_width, host->canvas.wallpaper_height, custom ? "Kabuk" : "Magma");
        }
        jpeg_destroy_decompress(&image->decoder);
        free(image->pixels);
        free(image);
    }
    fclose(file);
}

static int configured_path(char path[PATH_MAX])
{
    int fd = open_custom(KABUK_ORBIT_HOME "/wallpaper_path");
    if (fd < 0)
        return 0;
    struct stat info;
    ssize_t bytes = -1;
    if (!fstat(fd, &info) && S_ISREG(info.st_mode) && info.st_size > 0 && info.st_size < PATH_MAX)
        bytes = read(fd, path, PATH_MAX - 1);
    close(fd);
    if (bytes <= 0 || bytes != info.st_size || memchr(path, 0, (size_t)bytes))
        return 0;
    while (bytes && (path[bytes - 1] == '\n' || path[bytes - 1] == '\r'))
        --bytes;
    path[bytes] = 0;
    return bytes && !strpbrk(path, "\r\n");
}

void orbit_wallpaper_load(orbit_host *host)
{
    char configured[PATH_MAX];
    const char *wallpaper_path = getenv("NOPENIUM_WALLPAPER_PATH");
    if (!wallpaper_path && configured_path(configured))
        wallpaper_path = configured;
    if (wallpaper_path)
        try_wallpaper(host, wallpaper_path, 1);
    if (!host->canvas.wallpaper_width)
        try_wallpaper(host, MAGMA_ROOT "/assets/wallpapers/default-crimson.jpg", 0);
}
