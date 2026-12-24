/**
  ******************************************************************************
  * @file    test/images/test_flash_images.c
  * @brief   Host test for GUI/flash_images.c with the real list functions.
  *          The image segment is mapped to its original address 0x10040000,
  *          its content is built by the real picoload.
  ******************************************************************************
  */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "config/config.h"
#include "system/util.h"
#include "../../GUI/gui_def.h"
#include "../../GUI/gui_lists.h"
#include "../../GUI/flash_images.h"
#include "../../../fronius/src/common/pimg_format.h"

static int     failed;
static int     malloc_left = 1000;           /* my_malloc fails after that many calls */
static uint8_t *area;                        /* segment IMAGES                        */
static uint8_t original[PIMG_SIZE];          /* content built by picoload             */

#define CHECK(c) do { if (!(c)) { failed++; printf("FAILED line %d: %s\n", __LINE__, #c); } } while (0)

void *my_malloc(size_t bytes) { return malloc_left-- > 0 ? calloc(1, bytes) : NULL; }
void *my_free(void *ptr)      { free(ptr); return NULL; }

/* Built-in images and one font, like after GUI_Init_Images/Fonts_Core1 */
static const lv_image_dsc_t dsc_a, dsc_n;
static GUI_RawImage_T builtin[] = { {"Achtung", &dsc_a}, {"ScNeedle0", &dsc_n} };

static void init_list(void)
{
    while (GUI_item_list) LL_delete(&GUI_item_list, GUI_item_list);
    malloc_left = 1000;
    for (int i = 0; i < 2; i++)
        LL_append(&GUI_item_list, LL_New_Element(GUI_ELEM_RAWIMG, (void *)builtin[i].image, builtin[i].imagename, &builtin[i], 0, 0));
    LL_append(&GUI_item_list, LL_New_Element(GUI_ELEM_FONT, NULL, "Haus", NULL, 14, 0));
}

static int count(void)
{
    int n = 0;
    for (List_Elem_T *l = GUI_item_list; l; l = l->ll_next) n++;
    return n;
}

static List_Elem_T *find(const char *name)
{
    return LL_find_by_type_n_name(GUI_item_list, GUI_ELEM_RAWIMG, name);
}

static void fix_crc(void)
{
    PimgHeader *h = (PimgHeader *)area;
    h->crc = pimg_crc32(0, h, offsetof(PimgHeader, crc));
    h->crc = pimg_crc32(h->crc, area + sizeof *h, h->count * sizeof(PimgEntry));
}

/* Restore the segment and the list, apply "change", then call the function */
#define LOAD(change) do { memcpy(area, original, sizeof original); init_list(); change; GUI_Init_FlashImages_Core1(); } while (0)

int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    area = mmap((void *)PIMG_BASE, PIMG_SIZE, PROT_READ | PROT_WRITE,
                MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (area != (uint8_t *)PIMG_BASE) { perror("mmap"); return 2; }
    memset(original, 0xFF, sizeof original);
    FILE *f = fopen(argv[1], "rb");
    if (!f || fread(original, 1, sizeof original, f) == 0) { perror(argv[1]); return 2; }
    fclose(f);

    /* images: Achtung (same name as a built-in one), Haus, Zug */
    LOAD((void)0);
    CHECK(count() == 5);
    CHECK(GUI_item_list == find("Achtung"));                    /* position 1 is kept */
    CHECK(find("Achtung")->ll_lvgl_obj != &dsc_a);
    CHECK(find("ScNeedle0")->ll_lvgl_obj == &dsc_n);
    List_Elem_T *l = find("Haus");
    CHECK(l && l->ll_type == GUI_ELEM_RAWIMG);
    if (l) {
        const lv_image_dsc_t *d = l->ll_lvgl_obj;
        const GUI_RawImage_T *r = l->ll_entry;
        CHECK(r->image == d && strcmp(r->imagename, "Haus") == 0);
        CHECK((uint8_t *)l->ll_name > area && (uint8_t *)l->ll_name < area + PIMG_SECTOR);
        CHECK(d->header.magic == LV_IMAGE_HEADER_MAGIC && d->header.cf == LV_COLOR_FORMAT_RGB565);
        CHECK(d->header.w == 20 && d->header.h == 10 && d->header.stride == 40 && d->header.flags == 0);
        CHECK(d->data_size == 400 && d->data == area + 2 * PIMG_SECTOR);
        CHECK(d->data[0] == 'H' && d->data[399] == 'H');
    }
    CHECK(LL_find_nth(GUI_item_list, GUI_ELEM_RAWIMG, 3) == l); /* numbered after the built-in ones */

    /* erased, foreign or damaged directory: only built-in images */
    LOAD(memset(area, 0xFF, PIMG_SECTOR));      CHECK(count() == 3 && find("Achtung")->ll_lvgl_obj == &dsc_a);
    LOAD(memset(area, 0x00, PIMG_SECTOR));      CHECK(count() == 3);
    LOAD(area[70] ^= 1);                        CHECK(count() == 3);
    LOAD(((PimgHeader *)area)->count = ~0u);    CHECK(count() == 3);

    /* one damaged image or entry: the others are loaded */
    LOAD(area[2 * PIMG_SECTOR] ^= 1);           CHECK(count() == 4 && !find("Haus") && find("Zug"));
    LOAD(((PimgEntry *)pimg_entry(area, 1))->dsc.data = 0x10100000; fix_crc());
                                                CHECK(count() == 4 && !find("Haus") && find("Zug"));

    /* no heap left */
    LOAD(malloc_left = 1);                      CHECK(count() == 4 && find("Haus") && !find("Zug"));

    printf("test_flash_images: %s\n", failed ? "FAILED" : "ok");
    return failed ? 1 : 0;
}
