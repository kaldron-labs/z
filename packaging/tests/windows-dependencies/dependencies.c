#include <stdio.h>

#include <gtk/gtk.h>
#include <libpq-fe.h>
#include <sqlite3.h>
#include <zstd.h>

static int check_gtk(void)
{
  GSettingsSchemaSource *source = g_settings_schema_source_get_default();
  GSettingsSchema *schema = source ?
    g_settings_schema_source_lookup(source, "org.gtk.Settings.FileChooser", TRUE) : NULL;
  if (!schema) {
    fputs("GTK FileChooser settings schema is unavailable\n", stderr);
    return 1;
  }
  g_settings_schema_unref(schema);

  static const char svg[] =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"2\" height=\"2\">"
    "<rect width=\"2\" height=\"2\" fill=\"green\"/></svg>";
  GInputStream *stream = g_memory_input_stream_new_from_data(svg, sizeof(svg) - 1, NULL);
  GError *error = NULL;
  GdkPixbuf *image = gdk_pixbuf_new_from_stream(stream, NULL, &error);
  g_object_unref(stream);
  if (!image) {
    fprintf(stderr, "GTK SVG loader failed: %s\n", error ? error->message : "unknown error");
    g_clear_error(&error);
    return 1;
  }
  g_object_unref(image);
  return 0;
}

int main(void)
{
  int sqlite = sqlite3_libversion_number();
  int postgres = PQlibVersion();
  unsigned gtk = gtk_get_major_version();
  printf("SQLite %d, PostgreSQL libpq %d, GTK %u.%u.%u, Zstandard %s\n",
         sqlite, postgres, gtk, gtk_get_minor_version(), gtk_get_micro_version(),
         ZSTD_versionString());
  if (sqlite < 3037000 || postgres < 160000 || gtk != 3)
    return 1;
  return check_gtk();
}
