#include "e.h"
#include <math.h>

E_API double e_scale = 1.0;

static Ecore_Event_Handler *_randr_handler = NULL;

static Eina_Bool
_e_scale_dpi_valid(double dpi)
{
   return isfinite(dpi) && (dpi >= 30.0) && (dpi <= 500.0);
}

static Eina_Bool
_e_scale_cb_randr_change(void *data EINA_UNUSED, int type EINA_UNUSED, void *event EINA_UNUSED)
{
   if (e_config && e_config->scale.use_dpi)
     e_scale_update();
   return ECORE_CALLBACK_RENEW;
}

EINTERN int
e_scale_init(void)
{
   e_scale_update();
   _randr_handler = ecore_event_handler_add(E_EVENT_RANDR_CHANGE,
                                            _e_scale_cb_randr_change, NULL);
   return 1;
}

EINTERN int
e_scale_shutdown(void)
{
   E_FREE_FUNC(_randr_handler, ecore_event_handler_del);
   return 1;
}

E_API double
e_scale_dpi_get(void)
{
   // this is a general dpi across all screens thing
   if ((e_randr2) && (e_randr2->screens))
     {
        Eina_List *l;
        E_Randr2_Screen *sc;
        double total_dpi = 0.0;
        int total_screens = 0;

        EINA_LIST_FOREACH(e_randr2->screens, l, sc)
          {
             if ((sc->config.enabled) &&
                 (sc->config.mode.w > 0) && (sc->config.mode.h > 0) &&
                 (sc->info.size.w > 0) && (sc->info.size.h > 0))
               {
                  double dpi = ((((double)sc->config.mode.w * 25.4) /
                                 (double)sc->info.size.w) +
                                (((double)sc->config.mode.h * 25.4) /
                                 (double)sc->info.size.h)) / 2.0;
                  if (_e_scale_dpi_valid(dpi))
                    {
                       total_dpi += dpi;
                       total_screens++;
                    }
               }
          }
        if ((total_dpi > 0.0) && (total_screens > 0))
          return total_dpi / (double)total_screens;
     }
   // fall back to old way
#ifndef HAVE_WAYLAND_ONLY
   if (e_comp && (e_comp->comp_type == E_PIXMAP_TYPE_X))
     {
        int x_core_dpi = ecore_x_dpi_get();
        if (_e_scale_dpi_valid((double)x_core_dpi))
          return (double)x_core_dpi;
        return 75.0;
     }
#endif
#ifdef HAVE_WAYLAND
   if (e_comp && (e_comp->comp_type == E_PIXMAP_TYPE_WL))
     {
        double dpi;
        int xdpi = 0, ydpi = 0;

        if (e_comp->ee)
          ecore_evas_screen_dpi_get(e_comp->ee, &xdpi, &ydpi);
        if (!_e_scale_dpi_valid((double)xdpi)) xdpi = 75;
        if (!_e_scale_dpi_valid((double)ydpi)) ydpi = 75;
        dpi = (((double)xdpi + (double)ydpi) / 2.0);
        return dpi;
     }
#endif
   return 75.0;
}

E_API void
e_scale_update(void)
{
   char buf[128];
   double min, max;
   long milli;
   int cursor_px;

   min = e_config->scale.min;
   max = e_config->scale.max;
   if (!isfinite(min) || (min < 0.25)) min = 0.25;
   if (!isfinite(max) || (max > 8.0)) max = 8.0;
   if (max < min) max = min;

   if (e_config->scale.use_dpi)
     {
        int base_dpi = e_config->scale.base_dpi;
        if (base_dpi <= 0) base_dpi = 90;
        e_scale = e_scale_dpi_get() / (double)base_dpi;
     }
   else if (e_config->scale.use_custom)
     e_scale = e_config->scale.factor;
   else
     e_scale = 1.0;

   if (!isfinite(e_scale) || (e_scale <= 0.0)) e_scale = 1.0;
   if      (e_scale > max) e_scale = max;
   else if (e_scale < min) e_scale = min;

   elm_config_scale_set(e_scale);
   elm_config_all_flush();
   edje_scale_set(e_scale);
   /* Format E_SCALE in C-locale decimal notation so non-English locales
    * (e.g. da_DK using ',') do not break parsers in child processes. */
   milli = lround(e_scale * 1000.0);
   snprintf(buf, sizeof(buf), "%ld.%03ld", milli / 1000, labs(milli % 1000));
   e_util_env_set("E_SCALE", buf);
#ifdef HAVE_WAYLAND
   if (e_comp && (e_comp->comp_type == E_PIXMAP_TYPE_WL))
     {
        int wl_scale = 1;

        if (e_comp_wl && e_comp_wl->outputs)
          {
             E_Comp_Wl_Output *out = eina_list_data_get(e_comp_wl->outputs);
             if (out && (out->scale >= 1.0))
               wl_scale = (int)(out->scale + 0.5);
          }
        else
          {
             const char *s = getenv("E_WL_OUTPUT_SCALE");
             if (s && s[0])
               {
                  int v = atoi(s);
                  if (v > 0) wl_scale = v;
               }
          }
        if (wl_scale > 1)
          {
             /* EFL Wayland clients (e.g. Terminology) do not set buffer_scale,
              * so the compositor scales their buffers by wl_output.scale.
              * Divide ELM_SCALE by wl_scale to avoid double-scaling while
              * preserving any extra user scale above the integer output scale. */
             double elm_sc = e_scale / (double)wl_scale;
             long emilli;

             if (elm_sc < 0.5) elm_sc = 0.5;
             emilli = lround(elm_sc * 1000.0);
             snprintf(buf, sizeof(buf), "%ld.%03ld", emilli / 1000, labs(emilli % 1000));
             e_util_env_set("ELM_SCALE", buf);
          }
        else
          e_util_env_set("ELM_SCALE", NULL);
     }
#endif
   if (e_config->cursor_size > 0)
     {
        cursor_px = (int)lround((double)e_config->cursor_size * e_scale);
        if (cursor_px < 16) cursor_px = 16;
        else if (cursor_px > 128) cursor_px = 128;
        snprintf(buf, sizeof(buf), "%d", cursor_px);
        e_util_env_set("XCURSOR_SIZE", buf);
     }
   e_hints_scale_update();
   e_pointers_size_set(e_config->cursor_size);
#ifndef HAVE_WAYLAND_ONLY
   e_xsettings_config_update();
   if (e_comp_util_has_x() && e_config->scale.set_xapp_dpi)
     {
        int xbase = e_config->scale.xapp_base_dpi;
        int xdpi;

        if (xbase <= 0) xbase = 75;
        xdpi = (int)lround((double)xbase * e_scale);
        if (xdpi < 48) xdpi = 48;
        else if (xdpi > 576) xdpi = 576;
        snprintf(buf, sizeof(buf), "%i", xdpi);
        ecore_x_resource_db_string_set("Xft.dpi", buf);
        ecore_x_resource_db_string_set("Xft.hinting", "1");
        ecore_x_resource_db_string_set("Xft.antialias", "1");
        ecore_x_resource_db_string_set("Xft.autohint", "0");
        ecore_x_resource_db_string_set("Xft.hintstyle", "hintfull");
        ecore_x_resource_db_string_set("Xft.rgba", "none");
        ecore_x_resource_db_flush();
     }
#endif
}
