#include <gtk/gtk.h>
#include <gio/gio.h>
#include <string.h>

static GtkStatusIcon *tray_icon = NULL;
static GFileMonitor *menu_monitor_file = NULL;
static GFileMonitor *menu_monitor_dir  = NULL;
static gchar       **menu_items = NULL; /* NULL-terminated */
static gchar        *menu_path = NULL;
static gchar        *icon_path = NULL;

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

static void tb_reinit_menu(void) {
  tb_free_menu_items();

  if (!g_file_test(menu_path, G_FILE_TEST_EXISTS)) {
    g_message("menu.sh not found, context menu will only show Quit");
    return;
  }

  gchar *stdout_str = NULL;
  gsize  stdout_len = 0;
  GError *err = NULL;

  /* Prefer executing directly if executable; otherwise run via /bin/sh */
  gboolean is_exec = g_file_test(menu_path, G_FILE_TEST_IS_EXECUTABLE);
  gchar *argv_exec[] = { (gchar*)menu_path, "-l", NULL };
  gchar *argv_sh[]   = { "/bin/sh", (gchar*)menu_path, "-l", NULL };
  gchar **argv = is_exec ? argv_exec : argv_sh;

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
      if (*s != '\0') g_ptr_array_add(arr, s);
      else g_free(s);
    }
    g_strfreev(lines);
  }
  g_clear_pointer(&stdout_str, g_free);

  g_ptr_array_sort(arr, (GCompareFunc)g_strcmp0);
  /* Transfer to NULL-terminated string vector */
  g_ptr_array_add(arr, NULL);
  menu_items = (gchar**)g_ptr_array_free(arr, FALSE);
}

static void tb_run_action(const gchar *label) {
  if (!label || !*label) return;

  if (!g_file_test(menu_path, G_FILE_TEST_EXISTS)) {
    g_message("menu.sh not found; ignoring action: %s", label);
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
    }
  } else {
    gchar *argv[] = { "/bin/sh", (gchar*)menu_path, (gchar*)label, NULL };
    if (!g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH,
                       NULL, NULL, NULL, &err)) {
      g_warning("Failed to run /bin/sh menu.sh '%s': %s", label, err->message);
      g_clear_error(&err);
    }
  }
}

static void on_menu_item_activate(GtkMenuItem *mi, gpointer user_data) {
  const gchar *label = (const gchar*)user_data;
  tb_run_action(label);
}

static void tb_popup_menu(GtkStatusIcon *status_icon,
                          guint button, guint activate_time, gpointer user_data) {
  GtkWidget *menu = gtk_menu_new();

  /* Build items from cached list */
  guint count = 0;
  if (menu_items) {
    for (gchar **p = menu_items; *p; ++p) {
      GtkWidget *item = gtk_menu_item_new_with_label(*p);
      g_signal_connect(item, "activate",
                       G_CALLBACK(on_menu_item_activate), g_strdup(*p));
      /* Ensure the duplicated label is freed when the handler is disconnected */
      g_object_set_data_full(G_OBJECT(item), "label",
                             g_object_get_data(G_OBJECT(item), "label"), g_free);
      gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
      count++;
    }
  }

  if (count > 0) {
    GtkWidget *sep = gtk_separator_menu_item_new();
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), sep);
  }

  GtkWidget *quit = gtk_menu_item_new_with_label("Quit");
  g_signal_connect_swapped(quit, "activate", G_CALLBACK(gtk_main_quit), NULL);
  gtk_menu_shell_append(GTK_MENU_SHELL(menu), quit);

  gtk_widget_show_all(menu);
  gtk_menu_popup(GTK_MENU(menu), NULL, NULL,
                 (GtkMenuPositionFunc)gtk_status_icon_position_menu,
                 status_icon, button, activate_time);
}

static void on_tray_activate(GtkStatusIcon *status_icon, gpointer user_data) {
  /* Left-click intentionally does nothing. */
  (void)status_icon; (void)user_data;
}

static void tb_load_icon(void) {
  if (g_file_test(icon_path, G_FILE_TEST_EXISTS)) {
    gtk_status_icon_set_from_file(tray_icon, icon_path);
  } else {
    /* Fallback so the icon still appears if the file is missing */
    gtk_status_icon_set_from_icon_name(tray_icon, "application-default-icon");
  }
  gtk_status_icon_set_visible(tray_icon, TRUE);
  gtk_status_icon_set_tooltip_text(tray_icon, "traybuddy");
}

static void on_menu_file_changed(GFileMonitor *monitor, GFile *file,
                                 GFile *other_file, GFileMonitorEvent etype,
                                 gpointer user_data) {
  (void)monitor; (void)file; (void)other_file; (void)etype; (void)user_data;
  tb_reinit_menu();
}

static void on_menu_dir_changed(GFileMonitor *monitor, GFile *file,
                                GFile *other_file, GFileMonitorEvent etype,
                                gpointer user_data) {
  (void)monitor; (void)other_file; (void)etype; (void)user_data;
  if (!file) return;
  gchar *basename = g_file_get_basename(file);
  if (basename && g_strcmp0(basename, "menu.sh") == 0) {
    tb_reinit_menu();
  }
  g_free(basename);
}

static void tb_setup_monitors(void) {
  GError *err = NULL;

  /* Try to monitor the file directly (works even if it doesn't exist on many backends) */
  GFile *mf = g_file_new_for_path(menu_path);
  menu_monitor_file = g_file_monitor_file(mf, G_FILE_MONITOR_NONE, NULL, &err);
  if (menu_monitor_file) {
    g_signal_connect(menu_monitor_file, "changed",
                     G_CALLBACK(on_menu_file_changed), NULL);
  } else {
    g_clear_error(&err);
  }
  g_object_unref(mf);

  /* Also monitor the parent directory to catch create/rename on all platforms */
  GFile *md = g_file_new_for_path(g_path_get_dirname(menu_path));
  menu_monitor_dir = g_file_monitor_directory(md, G_FILE_MONITOR_NONE, NULL, &err);
  if (menu_monitor_dir) {
    g_signal_connect(menu_monitor_dir, "changed",
                     G_CALLBACK(on_menu_dir_changed), NULL);
  } else {
    if (err) {
      g_warning("Directory monitor failed: %s", err->message);
      g_clear_error(&err);
    }
  }
  g_object_unref(md);
}

int main(int argc, char **argv) {
  gtk_init(&argc, &argv);

  menu_path = tb_build_path("menu.sh");
  icon_path = tb_build_path("icon.png");

  tray_icon = gtk_status_icon_new();
  tb_load_icon();

  g_signal_connect(tray_icon, "popup-menu", G_CALLBACK(tb_popup_menu), NULL);
  g_signal_connect(tray_icon, "activate",    G_CALLBACK(on_tray_activate), NULL);

  /* Initial menu init on startup */
  tb_reinit_menu();

  /* Watch menu.sh for changes and reinit when it changes */
  tb_setup_monitors();

  gtk_main();

  if (menu_monitor_file) g_object_unref(menu_monitor_file);
  if (menu_monitor_dir)  g_object_unref(menu_monitor_dir);
  tb_free_menu_items();
  g_clear_pointer(&menu_path, g_free);
  g_clear_pointer(&icon_path, g_free);
  return 0;
}
