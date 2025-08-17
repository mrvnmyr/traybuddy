#include <gtk/gtk.h>
#include <gio/gio.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <string.h>

static GtkStatusIcon *tray_icon = NULL;

/* menu.sh monitors */
static GFileMonitor *menu_monitor_file = NULL;
static GFileMonitor *menu_monitor_dir  = NULL;

/* icon.png monitors */
static GFileMonitor *icon_monitor_file = NULL;
static GFileMonitor *icon_monitor_dir  = NULL;

static gchar       **menu_items = NULL; /* NULL-terminated */
static gchar        *menu_path = NULL;
static gchar        *icon_path = NULL;

/* Debug flag and helper */
static gboolean opt_debug = FALSE;
#define TB_DEBUG(...) do { if (opt_debug) g_message(__VA_ARGS__); } while (0)

static gchar* tb_build_path(const gchar *leaf) {
  const gchar *home = g_get_home_dir();
  return g_build_filename(home, ".config", "traybuddy", leaf, NULL);
}

static void tb_free_menu_items(void) {
  if (menu_items) {
    g_strfreev(menu_items);
    menu_items = NULL;
  }
}

static void tb_load_icon(void) {
  if (!tray_icon) return;

  if (g_file_test(icon_path, G_FILE_TEST_EXISTS)) {
    GError *err = NULL;
    GdkPixbuf *pb = gdk_pixbuf_new_from_file(icon_path, &err);
    if (!pb) {
      g_warning("Icon load failed from %s: %s; falling back to name.",
                icon_path, err ? err->message : "unknown error");
      g_clear_error(&err);
      G_GNUC_BEGIN_IGNORE_DEPRECATIONS
      gtk_status_icon_set_from_icon_name(tray_icon, "application-default-icon");
      G_GNUC_END_IGNORE_DEPRECATIONS
    } else {
      G_GNUC_BEGIN_IGNORE_DEPRECATIONS
      gtk_status_icon_set_from_pixbuf(tray_icon, pb);
      G_GNUC_END_IGNORE_DEPRECATIONS
      g_object_unref(pb);
      TB_DEBUG("Icon loaded from %s", icon_path);
    }
  } else {
    TB_DEBUG("Icon file %s not found; using fallback name.", icon_path);
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    gtk_status_icon_set_from_icon_name(tray_icon, "application-default-icon");
    G_GNUC_END_IGNORE_DEPRECATIONS
  }
  G_GNUC_BEGIN_IGNORE_DEPRECATIONS
  gtk_status_icon_set_visible(tray_icon, TRUE);
  gtk_status_icon_set_tooltip_text(tray_icon, "traybuddy");
  G_GNUC_END_IGNORE_DEPRECATIONS
}

static void tb_reinit_menu(void) {
  TB_DEBUG("Reinitializing menu from %s", menu_path);
  tb_free_menu_items();

  if (!g_file_test(menu_path, G_FILE_TEST_EXISTS)) {
    TB_DEBUG("menu.sh not found; menu will only show Quit.");
    return;
  }

  gchar *stdout_str = NULL;
  GError *err = NULL;

  /* Prefer executing directly if executable; otherwise run via /bin/sh */
  gboolean is_exec = g_file_test(menu_path, G_FILE_TEST_IS_EXECUTABLE);
  gchar *argv_exec[] = { (gchar*)menu_path, (gchar*)"-l", NULL };
  gchar *argv_sh[]   = { (gchar*)"/bin/sh", (gchar*)menu_path, (gchar*)"-l", NULL };
  gchar **argv = is_exec ? argv_exec : argv_sh;

  TB_DEBUG("Running: %s -l (exec=%s)",
           is_exec ? menu_path : "/bin/sh ... menu.sh",
           is_exec ? "true" : "false");

  if (!g_spawn_sync(NULL, argv, NULL, G_SPAWN_SEARCH_PATH,
                    NULL, NULL, &stdout_str, NULL, NULL, &err)) {
    g_warning("Failed to run menu.sh -l: %s", err->message);
    g_clear_error(&err);
    g_clear_pointer(&stdout_str, g_free);
    return;
  }

  /* Parse lines, trim, drop empties, sort alphabetically */
  GPtrArray *arr = g_ptr_array_new_with_free_func(g_free);
  if (stdout_str) {
    gchar **lines = g_strsplit(stdout_str, "\n", -1);
    for (gchar **p = lines; p && *p; ++p) {
      gchar *s = g_strdup(*p);
      if (!s) continue;
      g_strstrip(s);
      if (*s != '\0') {
        g_ptr_array_add(arr, s);
        TB_DEBUG("  parsed item candidate: '%s'", s);
      } else {
        g_free(s);
      }
    }
    g_strfreev(lines);
  }
  g_clear_pointer(&stdout_str, g_free);

  g_ptr_array_sort(arr, (GCompareFunc)g_strcmp0);
  g_ptr_array_add(arr, NULL);
  menu_items = (gchar**)g_ptr_array_free(arr, FALSE);

  guint count = 0;
  if (menu_items) {
    for (gchar **p = menu_items; *p; ++p) count++;
  }
  TB_DEBUG("Menu ready with %u item(s).", count);
}

static void tb_run_action(const gchar *label) {
  if (!label || !*label) return;

  TB_DEBUG("Executing action via menu.sh: '%s'", label);

  if (!g_file_test(menu_path, G_FILE_TEST_EXISTS)) {
    TB_DEBUG("menu.sh not found; ignoring action: %s", label);
    return;
  }

  gboolean is_exec = g_file_test(menu_path, G_FILE_TEST_IS_EXECUTABLE);
  GError *err = NULL;

  if (is_exec) {
    gchar *argv[] = { (gchar*)menu_path, (gchar*)label, NULL };
    if (!g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH,
                       NULL, NULL, NULL, &err)) {
      g_warning("Failed to run menu.sh '%s': %s", label, err->message);
      g_clear_error(&err);
    } else {
      TB_DEBUG("Spawned %s '%s' (exec=true)", menu_path, label);
    }
  } else {
    gchar *argv[] = { (gchar*)"/bin/sh", (gchar*)menu_path, (gchar*)label, NULL };
    if (!g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH,
                       NULL, NULL, NULL, &err)) {
      g_warning("Failed to run /bin/sh menu.sh '%s': %s", label, err->message);
      g_clear_error(&err);
    } else {
      TB_DEBUG("Spawned /bin/sh %s '%s' (exec=false)", menu_path, label);
    }
  }
}

static void on_menu_item_activate(GtkMenuItem *mi, gpointer user_data) {
  (void)mi;
  const gchar *label = (const gchar*)user_data;
  tb_run_action(label);
}

/* Proper GClosureNotify to free duplicated labels (avoids cast warning) */
static void tb_gclosure_free_str(gpointer data, GClosure *closure) {
  (void)closure;
  g_free(data);
}

static void tb_popup_menu(GtkStatusIcon *status_icon,
                          guint button, guint activate_time, gpointer user_data) {
  (void)user_data; (void)status_icon; (void)activate_time; (void)button;
  GtkWidget *menu = gtk_menu_new();

  TB_DEBUG("Building context menu for popup (button=%u, time=%u).",
           (unsigned)button, (unsigned)activate_time);

  /* Build items from cached list */
  guint count = 0;
  if (menu_items) {
    for (gchar **p = menu_items; *p; ++p) {
      GtkWidget *item = gtk_menu_item_new_with_label(*p);
      /* Ensure duplicated label is freed when signal handler is disconnected */
      g_signal_connect_data(item, "activate",
                            G_CALLBACK(on_menu_item_activate),
                            g_strdup(*p), tb_gclosure_free_str, 0);
      gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
      TB_DEBUG("  + item: %s", *p);
      count++;
    }
  }

  if (count > 0) {
    GtkWidget *sep = gtk_separator_menu_item_new();
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), sep);
    TB_DEBUG("  + separator (since %u item(s) above Quit)", count);
  }

  GtkWidget *quit = gtk_menu_item_new_with_label("Quit");
  g_signal_connect_swapped(quit, "activate", G_CALLBACK(gtk_main_quit), NULL);
  gtk_menu_shell_append(GTK_MENU_SHELL(menu), quit);
  TB_DEBUG("  + item: Quit");

  gtk_widget_show_all(menu);
  /* Use non-deprecated popup API */
  gtk_menu_popup_at_pointer(GTK_MENU(menu), NULL);
  TB_DEBUG("Context menu popped up at pointer.");
}

static void on_tray_activate(GtkStatusIcon *status_icon, gpointer user_data) {
  (void)status_icon; (void)user_data;
  TB_DEBUG("Tray icon activated (left click) -> no action.");
}

/* menu.sh change handlers */
static void on_menu_file_changed(GFileMonitor *monitor, GFile *file,
                                 GFile *other_file, GFileMonitorEvent etype,
                                 gpointer user_data) {
  (void)monitor; (void)file; (void)other_file; (void)user_data;
  TB_DEBUG("Detected change in %s; reloading menu. (etype=%u)", menu_path, (guint)etype);
  tb_reinit_menu();
}

static void on_menu_dir_changed(GFileMonitor *monitor, GFile *file,
                                GFile *other_file, GFileMonitorEvent etype,
                                gpointer user_data) {
  (void)monitor; (void)other_file; (void)user_data;
  if (!file) return;
  gchar *basename = g_file_get_basename(file);
  if (basename && g_strcmp0(basename, "menu.sh") == 0) {
    TB_DEBUG("Detected dir change for menu.sh (etype=%u); reloading menu.", (guint)etype);
    tb_reinit_menu();
  }
  g_free(basename);
}

/* icon.png change handlers */
static void on_icon_file_changed(GFileMonitor *monitor, GFile *file,
                                 GFile *other_file, GFileMonitorEvent etype,
                                 gpointer user_data) {
  (void)monitor; (void)file; (void)other_file; (void)user_data;
  TB_DEBUG("Detected change in %s; reloading icon. (etype=%u)", icon_path, (guint)etype);
  tb_load_icon();
}

static void on_icon_dir_changed(GFileMonitor *monitor, GFile *file,
                                GFile *other_file, GFileMonitorEvent etype,
                                gpointer user_data) {
  (void)monitor; (void)other_file; (void)user_data;
  if (!file) return;
  gchar *basename = g_file_get_basename(file);
  if (basename && g_strcmp0(basename, "icon.png") == 0) {
    TB_DEBUG("Detected dir change for icon.png (etype=%u); reloading icon.", (guint)etype);
    tb_load_icon();
  }
  g_free(basename);
}

static void tb_setup_menu_monitors(void) {
  GError *err = NULL;

  /* File monitor */
  GFile *mf = g_file_new_for_path(menu_path);
  menu_monitor_file = g_file_monitor_file(mf, G_FILE_MONITOR_NONE, NULL, &err);
  if (menu_monitor_file) {
    g_signal_connect(menu_monitor_file, "changed",
                     G_CALLBACK(on_menu_file_changed), NULL);
    TB_DEBUG("menu.sh file monitor attached to %s", menu_path);
  } else {
    g_warning("menu.sh file monitor failed: %s", err ? err->message : "unknown");
    g_clear_error(&err);
  }
  g_object_unref(mf);

  /* Directory monitor */
  char *mdir = g_path_get_dirname(menu_path);
  GFile *md = g_file_new_for_path(mdir);
  menu_monitor_dir = g_file_monitor_directory(md, G_FILE_MONITOR_NONE, NULL, &err);
  if (menu_monitor_dir) {
    g_signal_connect(menu_monitor_dir, "changed",
                     G_CALLBACK(on_menu_dir_changed), NULL);
    TB_DEBUG("menu.sh directory monitor attached to %s", mdir);
  } else {
    g_warning("menu.sh directory monitor failed: %s",
              err ? err->message : "unknown");
    g_clear_error(&err);
  }
  g_object_unref(md);
  g_free(mdir);
}

static void tb_setup_icon_monitors(void) {
  GError *err = NULL;

  /* File monitor */
  GFile *ifile = g_file_new_for_path(icon_path);
  icon_monitor_file = g_file_monitor_file(ifile, G_FILE_MONITOR_NONE, NULL, &err);
  if (icon_monitor_file) {
    g_signal_connect(icon_monitor_file, "changed",
                     G_CALLBACK(on_icon_file_changed), NULL);
    TB_DEBUG("icon.png file monitor attached to %s", icon_path);
  } else {
    g_warning("icon.png file monitor failed: %s", err ? err->message : "unknown");
    g_clear_error(&err);
  }
  g_object_unref(ifile);

  /* Directory monitor */
  char *idir = g_path_get_dirname(icon_path);
  GFile *id = g_file_new_for_path(idir);
  icon_monitor_dir = g_file_monitor_directory(id, G_FILE_MONITOR_NONE, NULL, &err);
  if (icon_monitor_dir) {
    g_signal_connect(icon_monitor_dir, "changed",
                     G_CALLBACK(on_icon_dir_changed), NULL);
    TB_DEBUG("icon.png directory monitor attached to %s", idir);
  } else {
    g_warning("icon.png directory monitor failed: %s",
              err ? err->message : "unknown");
    g_clear_error(&err);
  }
  g_object_unref(id);
  g_free(idir);
}

int main(int argc, char **argv) {
  /* Parse our options first so GTK doesn't see -d/--debug */
  GError *opt_err = NULL;
  GOptionEntry entries[] = {
    { "debug", 'd', 0, G_OPTION_ARG_NONE, &opt_debug, "Enable debug logging", NULL },
    { NULL }
  };
  GOptionContext *opt_ctx = g_option_context_new(NULL);
  g_option_context_add_main_entries(opt_ctx, entries, NULL);
  if (!g_option_context_parse(opt_ctx, &argc, &argv, &opt_err)) {
    g_printerr("Option parsing failed: %s\n", opt_err->message);
    g_error_free(opt_err);
    g_option_context_free(opt_ctx);
    return 1;
  }
  g_option_context_free(opt_ctx);

  gtk_init(&argc, &argv);

  menu_path = tb_build_path("menu.sh");
  icon_path = tb_build_path("icon.png");

  TB_DEBUG("Starting traybuddy (debug logging enabled).");
  TB_DEBUG("Using menu path: %s", menu_path);
  TB_DEBUG("Using icon path: %s", icon_path);

  G_GNUC_BEGIN_IGNORE_DEPRECATIONS
  tray_icon = gtk_status_icon_new();
  G_GNUC_END_IGNORE_DEPRECATIONS
  TB_DEBUG("Tray status icon created.");

  tb_load_icon();

  g_signal_connect(tray_icon, "popup-menu", G_CALLBACK(tb_popup_menu), NULL);
  g_signal_connect(tray_icon, "activate",    G_CALLBACK(on_tray_activate), NULL);
  TB_DEBUG("Tray icon signals connected.");

  /* Initial menu init on startup */
  tb_reinit_menu();

  /* Watch menu.sh and icon.png for changes */
  tb_setup_menu_monitors();
  tb_setup_icon_monitors();
  TB_DEBUG("File monitors initialized.");

  gtk_main();

  if (menu_monitor_file) g_object_unref(menu_monitor_file);
  if (menu_monitor_dir)  g_object_unref(menu_monitor_dir);
  if (icon_monitor_file) g_object_unref(icon_monitor_file);
  if (icon_monitor_dir)  g_object_unref(icon_monitor_dir);
  tb_free_menu_items();
  g_clear_pointer(&menu_path, g_free);
  g_clear_pointer(&icon_path, g_free);
  return 0;
}
