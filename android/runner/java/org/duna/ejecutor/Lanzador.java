package org.duna.ejecutor;

import android.app.Activity;
import android.app.ActivityManager;
import android.content.Intent;
import android.content.res.AssetManager;
import android.database.Cursor;
import android.graphics.Color;
import android.net.Uri;
import android.os.Bundle;
import android.provider.OpenableColumns;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.Switch;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.Arrays;
import java.util.Locale;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

// La entrada del ejecutor. Recibe un programa y lo corre en la actividad Programa,
// en un proceso limpio:
//   - abierto desde otra app (un .duna, o un .zip con el programa y sus módulos; el
//     extra "principal" dice cuál correr, si no es el de arriba);
//   - con el extra "ruta": un .duna que la app puede leer, que corre en su carpeta
//     (para probar por adb, en /sdcard/Android/data/io.github.xace_subnormal.duna.ejecutor/files);
//   - sin nada: muestra los ejemplos que trae la app.
// El modo de carga (optimizado o rápido) se elige con un interruptor y se recuerda;
// quien abre un programa puede pedir uno con el extra booleano "optimizar".
public class Lanzador extends Activity {
    @Override
    protected void onCreate(Bundle guardado) {
        super.onCreate(guardado);
        try {
            Revisor.prepararLib(this, new File(getFilesDir(), "lib"));
            Intent i = getIntent();
            String ruta = i.getStringExtra("ruta");
            if (ruta != null) {
                correr(new File(ruta));
                finish();
                return;
            }
            Uri uri = Intent.ACTION_SEND.equals(i.getAction()) ? i.getParcelableExtra(Intent.EXTRA_STREAM) : i.getData();
            if (uri != null) {
                correr(recibir(uri));
                finish();
                return;
            }
        } catch (IOException e) {
            Toast.makeText(this, e.getMessage(), Toast.LENGTH_LONG).show();
        }
        mostrarEjemplos();
    }

    private boolean espanol() { return Locale.getDefault().getLanguage().equals("es"); }

    // Optimizado: LLVM optimiza el programa (tarda más en arrancar, corre más rápido).
    private boolean optimizar() { return getSharedPreferences("ajustes", MODE_PRIVATE).getBoolean("optimizar", true); }

    // ---------------------------------------------------------------- ejemplos

    private void mostrarEjemplos() {
        LinearLayout lista = new LinearLayout(this);
        lista.setOrientation(LinearLayout.VERTICAL);
        lista.setPadding(32, 48, 32, 32);
        TextView titulo = new TextView(this);
        titulo.setText(espanol() ? "Duna — ejemplos" : "Duna — examples");
        titulo.setTextSize(24);
        titulo.setTextColor(Color.WHITE);
        lista.addView(titulo);
        TextView ayuda = new TextView(this);
        ayuda.setText(espanol()
                ? "Toca uno para correrlo. También puedes abrir un .duna o un .zip desde otra app."
                : "Tap one to run it. You can also open a .duna or a .zip from another app.");
        ayuda.setPadding(0, 8, 0, 16);
        lista.addView(ayuda);
        Switch modo = new Switch(this);
        modo.setChecked(optimizar());
        modo.setTextColor(Color.WHITE);
        modo.setPadding(0, 8, 0, 8);
        // Colores propios: los del tema del sistema pueden ser oscuros sobre el fondo
        // oscuro de la lista (en algunos teléfonos el interruptor no se veía).
        int[][] estados = {{android.R.attr.state_checked}, {}};
        modo.setThumbTintList(new android.content.res.ColorStateList(estados,
                new int[] {Color.rgb(255, 204, 0), Color.rgb(200, 200, 210)}));
        modo.setTrackTintList(new android.content.res.ColorStateList(estados,
                new int[] {Color.argb(140, 255, 204, 0), Color.rgb(85, 85, 102)}));
        modo.setText(espanol()
                ? "Optimizar (arranca más lento, corre más rápido)"
                : "Optimize (slower to start, runs faster)");
        modo.setOnCheckedChangeListener((b, si) ->
                getSharedPreferences("ajustes", MODE_PRIVATE).edit().putBoolean("optimizar", si).apply());
        lista.addView(modo);
        TextView espacio = new TextView(this);
        espacio.setPadding(0, 0, 0, 16);
        lista.addView(espacio);
        try {
            String[] nombres = getAssets().list("ejemplos");
            Arrays.sort(nombres);
            for (String n : nombres) {
                Button b = new Button(this);
                b.setText(n.replace(".duna", ""));
                b.setAllCaps(false);
                b.setOnClickListener(v -> {
                    try {
                        correr(desdeAssets(n));
                    } catch (IOException e) {
                        Toast.makeText(this, e.getMessage(), Toast.LENGTH_LONG).show();
                    }
                });
                lista.addView(b, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT));
            }
        } catch (IOException ignorado) {
        }
        Button licencias = new Button(this);
        licencias.setText(espanol() ? "Licencias y código fuente" : "Licenses and source code");
        licencias.setAllCaps(false);
        licencias.setBackgroundColor(Color.TRANSPARENT);
        licencias.setTextColor(Color.GRAY);
        licencias.setOnClickListener(v -> mostrarLicencias());
        lista.addView(licencias);
        ScrollView s = new ScrollView(this);
        s.setBackgroundColor(Color.rgb(18, 18, 24));
        s.addView(lista);
        setContentView(s);
    }

    private void mostrarLicencias() {
        TextView t = new TextView(this);
        t.setTypeface(android.graphics.Typeface.MONOSPACE);
        t.setTextSize(11);
        t.setPadding(32, 24, 32, 24);
        t.setTextIsSelectable(true);
        try (InputStream in = getAssets().open("licencias.txt")) {
            t.setText(new String(in.readAllBytes(), java.nio.charset.StandardCharsets.UTF_8));
            // Solo las direcciones completas (no README.md, que parece un dominio).
            android.text.util.Linkify.addLinks(t, java.util.regex.Pattern.compile("https?://[^\\s)>\"]*[^\\s).,>\"]"), null);
        } catch (IOException e) {
            t.setText(e.getMessage());
        }
        ScrollView s = new ScrollView(this);
        s.addView(t);
        new android.app.AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setView(s).setPositiveButton(android.R.string.ok, null).show();
    }

    // Un ejemplo es un .duna suelto o una carpeta con el principal (el de su nombre).
    // Se copian todos, porque uno puede usar los módulos de otro (bastion_gpu usa
    // ../bastion).
    private File desdeAssets(String nombre) throws IOException {
        File dir = carpetaLimpia();
        copiarAssets("ejemplos", dir);
        if (nombre.endsWith(".duna")) return new File(dir, nombre);
        return new File(new File(dir, nombre), nombre + ".duna");
    }

    // ---------------------------------------------------------------- de otra app

    private File recibir(Uri uri) throws IOException {
        String nombre = nombreDe(uri);
        File dir = carpetaLimpia();
        InputStream in = getContentResolver().openInputStream(uri);
        if (in == null) throw new IOException(uri.toString());
        if (!nombre.endsWith(".zip")) {
            if (!nombre.endsWith(".duna")) nombre = nombre + ".duna";
            copiar(in, new File(dir, nombre));
            return new File(dir, nombre);
        }
        // Un .zip: el principal es main.duna, el del nombre del zip o el único .duna de arriba.
        File principal = null;
        String base = nombre.substring(0, nombre.length() - 4);
        try (ZipInputStream z = new ZipInputStream(in)) {
            for (ZipEntry e; (e = z.getNextEntry()) != null; ) {
                File f = new File(dir, e.getName());
                if (!f.getCanonicalPath().startsWith(dir.getCanonicalPath() + File.separator))
                    throw new IOException("zip: " + e.getName());
                if (e.isDirectory()) { f.mkdirs(); continue; }
                f.getParentFile().mkdirs();
                copiarSinCerrar(z, f);
                String n = e.getName();
                if (!n.contains("/") && n.endsWith(".duna")
                        && (principal == null || n.equals("main.duna") || n.equals(base + ".duna")))
                    principal = f;
            }
        }
        // El IDE dice cuál es (puede estar en una carpeta).
        String pedido = getIntent().getStringExtra("principal");
        if (pedido != null) {
            File f = new File(dir, pedido);
            if (f.isFile() && f.getCanonicalPath().startsWith(dir.getCanonicalPath() + File.separator)) return f;
        }
        if (principal == null)
            throw new IOException(espanol() ? "el zip no tiene un .duna arriba" : "the zip has no top-level .duna");
        return principal;
    }

    private String nombreDe(Uri uri) {
        try (Cursor c = getContentResolver().query(uri, new String[] {OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (c != null && c.moveToFirst() && c.getString(0) != null) return c.getString(0);
        } catch (Exception ignorado) {
        }
        String s = uri.getLastPathSegment();
        return s == null ? "programa.duna" : s.substring(s.lastIndexOf('/') + 1);
    }

    // ---------------------------------------------------------------- correr

    private void correr(File programa) {
        // Un programa por proceso: si queda uno corriendo, se termina antes.
        ActivityManager am = (ActivityManager) getSystemService(ACTIVITY_SERVICE);
        if (am.getRunningAppProcesses() != null)
            for (ActivityManager.RunningAppProcessInfo p : am.getRunningAppProcesses())
                if (p.processName.endsWith(":programa")) android.os.Process.killProcess(p.pid);
        Intent i = new Intent(this, Programa.class);
        i.putExtra(Programa.RUTA, programa.getAbsolutePath());
        i.putExtra(Programa.LIB, new File(getFilesDir(), "lib").getAbsolutePath());
        i.putExtra(Programa.IDIOMA, espanol() ? "es" : "en");
        i.putExtra(Programa.OPTIMIZAR, getIntent().getBooleanExtra("optimizar", optimizar()));
        startActivity(i);
    }

    // ---------------------------------------------------------------- archivos

    private File carpetaLimpia() {
        File dir = new File(getFilesDir(), "programa");
        borrar(dir);
        dir.mkdirs();
        return dir;
    }

    private static void borrar(File f) {
        File[] hijos = f.listFiles();
        if (hijos != null) for (File h : hijos) borrar(h);
        f.delete();
    }

    private void copiarAssets(String desde, File hacia) throws IOException {
        AssetManager a = getAssets();
        String[] hijos = a.list(desde);
        if (hijos == null || hijos.length == 0) {  // un archivo
            hacia.getParentFile().mkdirs();
            copiar(a.open(desde), hacia);
            return;
        }
        hacia.mkdirs();
        for (String h : hijos) copiarAssets(desde + "/" + h, new File(hacia, h));
    }

    private static void copiar(InputStream in, File f) throws IOException {
        try (InputStream i = in) {
            copiarSinCerrar(i, f);
        }
    }

    private static void copiarSinCerrar(InputStream in, File f) throws IOException {
        try (OutputStream out = new FileOutputStream(f)) {
            byte[] b = new byte[65536];
            for (int n; (n = in.read(b)) > 0; ) out.write(b, 0, n);
        }
    }
}
