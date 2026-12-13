/* Hostile Wayland client security hardening regression test:
 *  - Oversized multibyte UTF-8 window titles (xdg_toplevel.set_title)
 *  - Extreme/overflowing wl_region coordinates scaled at output scale 2
 *  - Negative & flooded wl_surface.damage / damage_buffer requests
 *  - Oversized zwp_text_input_v3 surrounding_text (>4000 bytes) & INT32_MAX cursor rect
 *  - xdg-foreign v2 UUID handle format & self-parenting rejection (no NULL crash)
 *  - Under-sized wl_shm stride rejected with WL_SHM_ERROR_INVALID_STRIDE
 */
#define _GNU_SOURCE 1
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>

#include "e_wl_testkit.h"
#include "xdg-foreign-unstable-v2-client-protocol.h"
#include "text-input-unstable-v3-client-protocol.h"

#define PROG "test-security-hardening"
#define APP_ID "e.test.security-hardening"

static char exported_handle[128];

static void
_handle_v2(void *d __attribute__((unused)),
           struct zxdg_exported_v2 *e __attribute__((unused)),
           const char *h)
{
   snprintf(exported_handle, sizeof(exported_handle), "%s", h);
}

static const struct zxdg_exported_v2_listener _exported_v2_listener = {
   .handle = _handle_v2,
};

static void
_imported_destroyed_v2(void *d __attribute__((unused)),
                       struct zxdg_imported_v2 *i __attribute__((unused)))
{
}

static const struct zxdg_imported_v2_listener _imported_v2_listener = {
   .destroyed = _imported_destroyed_v2,
};

static void
_ti_enter(void *d __attribute__((unused)), struct zwp_text_input_v3 *ti __attribute__((unused)),
          struct wl_surface *s __attribute__((unused)))
{
}

static void
_ti_leave(void *d __attribute__((unused)), struct zwp_text_input_v3 *ti __attribute__((unused)),
          struct wl_surface *s __attribute__((unused)))
{
}

static void
_ti_preedit(void *d __attribute__((unused)), struct zwp_text_input_v3 *ti __attribute__((unused)),
            const char *t __attribute__((unused)), int32_t b __attribute__((unused)),
            int32_t e __attribute__((unused)))
{
}

static void
_ti_commit(void *d __attribute__((unused)), struct zwp_text_input_v3 *ti __attribute__((unused)),
           const char *t __attribute__((unused)))
{
}

static void
_ti_delete(void *d __attribute__((unused)), struct zwp_text_input_v3 *ti __attribute__((unused)),
           uint32_t b __attribute__((unused)), uint32_t a __attribute__((unused)))
{
}

static void
_ti_done(void *d __attribute__((unused)), struct zwp_text_input_v3 *ti __attribute__((unused)),
         uint32_t s __attribute__((unused)))
{
}

static const struct zwp_text_input_v3_listener _ti_listener = {
   .enter = _ti_enter,
   .leave = _ti_leave,
   .preedit_string = _ti_preedit,
   .commit_string = _ti_commit,
   .delete_surrounding_text = _ti_delete,
   .done = _ti_done,
};

static int
_is_uuid_lower(const char *s)
{
   int i;

   if (strlen(s) != 36) return 0;
   for (i = 0; i < 36; i++)
     {
        if (i == 8 || i == 13 || i == 18 || i == 23)
          {
             if (s[i] != '-') return 0;
          }
        else if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f')))
          return 0;
     }
   return 1;
}

static void
_test_undersized_shm_stride(Tk *main_tk)
{
   Tk *bad;
   struct wl_shm *shm;
   struct wl_shm_pool *pool;
   struct wl_buffer *buf;
   struct wl_surface *surf;
   int fd, err;
   const struct wl_interface *iface = NULL;

   bad = tk_connect(PROG "-bad-shm");
   shm = tk_bind(bad, &wl_shm_interface, 1);
   if (!shm) tk_fail(main_tk, "could not bind wl_shm");

   fd = memfd_create("bad-shm", MFD_CLOEXEC);
   if (fd < 0) tk_fail(main_tk, "memfd_create failed");
   if (ftruncate(fd, 4096) != 0) tk_fail(main_tk, "ftruncate failed");

   pool = wl_shm_create_pool(shm, fd, 4096);
   close(fd);
   /* width=100, height=10, ARGB8888 needs stride >= 400; pass 100 (< 400) */
   buf = wl_shm_pool_create_buffer(pool, 0, 100, 10, 100, WL_SHM_FORMAT_ARGB8888);
   surf = tk_surface_new(bad);
   wl_surface_attach(surf, buf, 0, 0);
   wl_surface_commit(surf);

   err = tk_protocol_error(bad, &iface);
   if (err < 0)
     tk_fail(main_tk, "under-sized wl_shm stride did not trigger protocol error");
   if (iface != &wl_buffer_interface || err != WL_SHM_ERROR_INVALID_STRIDE)
     tk_fail(main_tk, "expected wl_buffer:WL_SHM_ERROR_INVALID_STRIDE, got %s:%d",
             iface ? iface->name : "(null)", err);

   tk_disconnect(bad);
}

static void
_test_self_parent_rejected(Tk *main_tk)
{
   Tk *bad;
   Tk_Toplevel *top;
   struct zxdg_exporter_v2 *exporter;
   struct zxdg_importer_v2 *importer;
   struct zxdg_exported_v2 *ex;
   struct zxdg_imported_v2 *im;
   const struct wl_interface *iface = NULL;
   int err;

   bad = tk_connect(PROG "-self-parent");
   exporter = tk_bind(bad, &zxdg_exporter_v2_interface, 1);
   importer = tk_bind(bad, &zxdg_importer_v2_interface, 1);
   if (!exporter || !importer)
     tk_fail(main_tk, "could not bind xdg-foreign v2");
   top = tk_toplevel_new(bad, APP_ID ".self", "self-parent", 100, 100);

   exported_handle[0] = '\0';
   ex = zxdg_exporter_v2_export_toplevel(exporter, tk_toplevel_surface(top));
   zxdg_exported_v2_add_listener(ex, &_exported_v2_listener, NULL);
   tk_sync(bad);

   if (!_is_uuid_lower(exported_handle))
     tk_fail(main_tk, "xdg-foreign v2 handle is not a 36-char UUID: '%s'", exported_handle);

   im = zxdg_importer_v2_import_toplevel(importer, exported_handle);
   zxdg_imported_v2_add_listener(im, &_imported_v2_listener, NULL);
   zxdg_imported_v2_set_parent_of(im, tk_toplevel_surface(top));

   err = tk_protocol_error(bad, &iface);
   if (err < 0)
     tk_fail(main_tk, "xdg-foreign self-parenting did not trigger protocol error");

   tk_disconnect(bad);
}

int
main(void)
{
   Tk *tk;
   Tk_Toplevel *top;
   struct wl_compositor *comp;
   struct wl_seat *seat;
   struct wl_test *test;
   struct wl_region *reg;
   struct zwp_text_input_manager_v3 *ti_mgr;
   struct zwp_text_input_v3 *ti;
   struct wl_surface *surf;
   char long_utf8_title[1025];
   /* Exceeds text-input-v3 4000-byte cap while staying within Wayland's 4096-byte wire message limit */
   char huge_surrounding[4021];
   int i;

   tk = tk_connect(PROG);
   comp = tk_bind(tk, &wl_compositor_interface, 4);
   seat = tk_bind(tk, &wl_seat_interface, 5);
   test = tk_bind(tk, &wl_test_interface, 10);
   if (!comp || !seat || !test)
     tk_fail(tk, "could not bind core globals");

   top = tk_toplevel_new(tk, APP_ID, "security", 200, 150);
   surf = tk_toplevel_surface(top);

   /* 1. Oversized 4-byte UTF-8 title (256 emoji = 1024 bytes) */
   for (i = 0; i < 256; i++)
     memcpy(long_utf8_title + i * 4, "\xF0\x9F\x9A\x80", 4);
   long_utf8_title[1024] = '\0';
   xdg_toplevel_set_title(tk_toplevel_xdg(top), long_utf8_title);
   wl_surface_commit(surf);
   tk_sync(tk);

   /* 2. Output scale 2 + extreme wl_region coordinates */
   wl_test_output_scale_set(test, 0, 2);
   tk_sync(tk);

   reg = wl_compositor_create_region(comp);
   wl_region_add(reg, 0, 0, 65535, 65535);
   wl_region_add(reg, INT32_MAX - 10, 0, INT32_MAX, INT32_MAX);
   wl_region_add(reg, -100, -100, 50000, 50000);
   wl_surface_set_input_region(surf, reg);
   wl_surface_set_opaque_region(surf, reg);

   /* 3. Negative & flooded wl_surface.damage / damage_buffer */
   wl_surface_damage(surf, -50, -50, -10, -10);
   wl_surface_damage_buffer(surf, 0, 0, 0, -5);
   for (i = 0; i < 2000; i++)
     {
        wl_surface_damage(surf, i % 100, i % 100, 2, 2);
        wl_surface_damage_buffer(surf, i % 100, i % 100, 2, 2);
     }
   wl_surface_commit(surf);
   tk_sync(tk);
   wl_region_destroy(reg);

   /* 4. Hostile text-input v3: >4000 byte surrounding text + INT32_MAX cursor rect */
   ti_mgr = tk_bind(tk, &zwp_text_input_manager_v3_interface, 1);
   if (!ti_mgr) tk_fail(tk, "could not bind zwp_text_input_manager_v3");
   ti = zwp_text_input_manager_v3_get_text_input(ti_mgr, seat);
   zwp_text_input_v3_add_listener(ti, &_ti_listener, NULL);
   tk_sync(tk);

   memset(huge_surrounding, 'A', sizeof(huge_surrounding) - 1);
   huge_surrounding[sizeof(huge_surrounding) - 1] = '\0';
   zwp_text_input_v3_enable(ti);
   zwp_text_input_v3_set_surrounding_text(ti, huge_surrounding, 999999, -500);
   zwp_text_input_v3_set_cursor_rectangle(ti, INT32_MAX, INT32_MAX, INT32_MAX, INT32_MAX);
   zwp_text_input_v3_commit(ti);
   tk_sync(tk);
   zwp_text_input_v3_destroy(ti);

   /* 5. Hostile xdg-foreign self-parenting (separate connection) */
   _test_self_parent_rejected(tk);

   /* 6. Hostile under-sized wl_shm stride (separate connection) */
   _test_undersized_shm_stride(tk);

   /* Verify main compositor and primary client are still alive & healthy */
   wl_test_output_scale_set(test, 0, 1);
   tk_sync(tk);
   tk_expect(tk, APP_ID);

   tk_toplevel_del(top);
   tk_disconnect(tk);
   printf("%s: ok\n", PROG);
   return 0;
}
