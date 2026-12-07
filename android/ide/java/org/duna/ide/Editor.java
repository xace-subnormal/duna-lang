package org.duna.ide;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.ComponentName;
import android.content.Intent;
import android.content.ServiceConnection;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.Message;
import android.os.Messenger;
import android.os.RemoteException;
import android.content.res.AssetManager;
import android.graphics.Color;
import android.graphics.Insets;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.view.View;
import android.view.WindowInsets;
import android.app.AlertDialog;
import android.text.InputType;
import android.webkit.JavascriptInterface;
import android.webkit.JsPromptResult;
import android.webkit.JsResult;
import android.widget.EditText;
import android.webkit.WebChromeClient;
import android.webkit.WebSettings;
import android.webkit.WebView;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.Locale;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

// El IDE de Duna: un WebView con el editor (assets/ide, CodeMirror) y, para él, el
// puente "Duna" con los proyectos. Cada proyecto es una carpeta en
// files/proyectos con sus .duna (puede tener subcarpetas); el archivo .principal
// dice desde cuál se corre. Correr es mandarle el proyecto en un .zip al ejecutor
// (io.github.xace_subnormal.duna.ejecutor), que lo abre en su propio proceso.
public class Editor extends Activity {
    // El id de la app del ejecutor; sus clases de Java siguen en org.duna.ejecutor.
    static final String EJECUTOR = "io.github.xace_subnormal.duna.ejecutor";
    private WebView web;
    private File raiz;
    // Los paquetes se bajan de a uno, fuera del hilo de la interfaz.
    private final java.util.concurrent.ExecutorService hiloPaquetes = java.util.concurrent.Executors.newSingleThreadExecutor();

    // El servicio Revisor del ejecutor: los errores del proyecto mientras se escribe.
    private Messenger revisor;
    private final Messenger respuestas = new Messenger(new Handler(Looper.getMainLooper(), m -> {
        String json = m.getData().getString("json", "[]");
        web.evaluateJavascript("window.recibirErrores && recibirErrores(" + m.getData().getInt("id") + "," + json + ")", null);
        return true;
    }));
    private final ServiceConnection conexion = new ServiceConnection() {
        @Override public void onServiceConnected(ComponentName n, IBinder b) {
            revisor = new Messenger(b);
            web.evaluateJavascript("window.revisarAhora && revisarAhora()", null);
        }
        @Override public void onServiceDisconnected(ComponentName n) { revisor = null; }
    };

    @Override
    protected void onStart() {
        super.onStart();
        try {
            Intent i = new Intent().setComponent(new ComponentName(EJECUTOR, "org.duna.ejecutor.Revisor"));
            bindService(i, conexion, BIND_AUTO_CREATE);
        } catch (SecurityException e) {
            // Sin el permiso (otra firma): el editor anda igual, sin marcar errores.
        }
    }

    @Override
    protected void onStop() {
        super.onStop();
        try { unbindService(conexion); } catch (IllegalArgumentException ignorado) { }
        revisor = null;
    }

    @Override
    protected void onCreate(Bundle guardado) {
        super.onCreate(guardado);
        raiz = new File(getFilesDir(), "proyectos");
        raiz.mkdirs();
        web = new WebView(this);
        web.setBackgroundColor(Color.rgb(18, 18, 26));
        WebSettings s = web.getSettings();
        s.setJavaScriptEnabled(true);
        s.setDomStorageEnabled(true);
        s.setAllowFileAccess(true);
        web.setWebChromeClient(new Dialogos());  // alert, confirm y prompt
        web.addJavascriptInterface(new Puente(), "Duna");
        // Lo que tapan las barras del sistema y el teclado, como margen.
        web.setOnApplyWindowInsetsListener((v, ins) -> {
            if (Build.VERSION.SDK_INT >= 30) {
                Insets b = ins.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.ime());
                v.setPadding(b.left, b.top, b.right, b.bottom);
                return WindowInsets.CONSUMED;
            }
            return ins;
        });
        setContentView(web);
        web.loadUrl("file:///android_asset/ide/index.html");
    }

    @Override
    protected void onPause() {
        super.onPause();
        web.evaluateJavascript("window.guardarAhora && guardarAhora()", null);
    }

    @Override
    public void onBackPressed() {
        // Si el panel de proyectos está abierto, atrás lo cierra.
        // Si hay algo abierto encima (menú, tutorial, panel), atrás lo cierra.
        web.evaluateJavascript("window.atras ? atras() : 0", r -> { if (!"1".equals(r)) Editor.super.onBackPressed(); });
    }

    // alert, confirm y prompt de la página como diálogos de Android, sin el título
    // «La página file:// dice».
    class Dialogos extends WebChromeClient {
        private AlertDialog.Builder dialogo(String mensaje) {
            return new AlertDialog.Builder(Editor.this, android.R.style.Theme_DeviceDefault_Dialog_Alert).setMessage(mensaje);
        }

        @Override public boolean onJsAlert(WebView v, String url, String mensaje, JsResult r) {
            dialogo(mensaje).setPositiveButton(android.R.string.ok, (d, w) -> r.confirm())
                    .setOnCancelListener(d -> r.confirm()).show();
            return true;
        }

        @Override public boolean onJsConfirm(WebView v, String url, String mensaje, JsResult r) {
            dialogo(mensaje).setPositiveButton(android.R.string.ok, (d, w) -> r.confirm())
                    .setNegativeButton(android.R.string.cancel, (d, w) -> r.cancel())
                    .setOnCancelListener(d -> r.cancel()).show();
            return true;
        }

        @Override public boolean onJsPrompt(WebView v, String url, String mensaje, String inicial, JsPromptResult r) {
            EditText campo = new EditText(Editor.this);
            campo.setSingleLine(true);
            campo.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
            campo.setText(inicial);
            campo.selectAll();
            AlertDialog d = dialogo(mensaje).setView(campo)
                    .setPositiveButton(android.R.string.ok, (x, w) -> r.confirm(campo.getText().toString()))
                    .setNegativeButton(android.R.string.cancel, (x, w) -> r.cancel())
                    .setOnCancelListener(x -> r.cancel()).create();
            d.getWindow().setSoftInputMode(android.view.WindowManager.LayoutParams.SOFT_INPUT_STATE_VISIBLE);
            d.show();
            campo.requestFocus();
            return true;
        }
    }

    private boolean espanol() { return !Locale.getDefault().getLanguage().equals("en"); }
    private String tr(String es, String en) { return espanol() ? es : en; }

    // ---------------------------------------------------------------- rutas

    // Un nombre de proyecto: una carpeta, sin barras ni puntos al principio.
    private File proyecto(String p) throws IOException {
        if (p == null || p.isEmpty() || p.contains("/") || p.startsWith(".")) throw new IOException(tr("nombre inválido: ", "invalid name: ") + p);
        return new File(raiz, p);
    }

    // Un archivo dentro de un proyecto, sin salirse de él.
    private File archivo(String p, String f) throws IOException {
        File dir = proyecto(p);
        File a = new File(dir, f);
        if (f.isEmpty() || f.startsWith("/") || !a.getCanonicalPath().startsWith(dir.getCanonicalPath() + File.separator))
            throw new IOException(tr("nombre inválido: ", "invalid name: ") + f);
        return a;
    }

    private static void listar(File dir, String prefijo, List<String> salida) {
        File[] hijos = dir.listFiles();
        if (hijos == null) return;
        Arrays.sort(hijos);
        for (File h : hijos) {
            if (h.getName().startsWith(".")) continue;
            if (h.isDirectory()) listar(h, prefijo + h.getName() + "/", salida);
            else salida.add(prefijo + h.getName());
        }
    }

    // Las carpetas (también las vacías), con su ruta dentro del proyecto.
    private static void listarCarpetas(File dir, String prefijo, List<String> salida) {
        File[] hijos = dir.listFiles();
        if (hijos == null) return;
        Arrays.sort(hijos);
        for (File h : hijos) {
            if (h.getName().startsWith(".") || !h.isDirectory()) continue;
            salida.add(prefijo + h.getName());
            listarCarpetas(h, prefijo + h.getName() + "/", salida);
        }
    }

    private static String json(List<String> xs) {
        StringBuilder b = new StringBuilder("[");
        for (String x : xs) {
            if (b.length() > 1) b.append(',');
            b.append('"');
            for (char c : x.toCharArray()) {
                if (c == '"' || c == '\\') b.append('\\');
                if (c < 32) b.append(String.format("\\u%04x", (int) c));
                else b.append(c);
            }
            b.append('"');
        }
        return b.append(']').toString();
    }

    private static String leerTodo(InputStream in) throws IOException {
        try (InputStream i = in) {
            java.io.ByteArrayOutputStream b = new java.io.ByteArrayOutputStream();
            byte[] buf = new byte[65536];
            for (int n; (n = i.read(buf)) > 0; ) b.write(buf, 0, n);
            return b.toString("UTF-8");
        }
    }

    private static void escribirTodo(File f, String texto) throws IOException {
        f.getParentFile().mkdirs();
        try (OutputStream o = new FileOutputStream(f)) {
            o.write(texto.getBytes(StandardCharsets.UTF_8));
        }
    }

    private static void borrarTodo(File f) {
        File[] hijos = f.listFiles();
        if (hijos != null) for (File h : hijos) borrarTodo(h);
        f.delete();
    }

    private String principal(String p) throws IOException {
        File marca = new File(proyecto(p), ".principal");
        List<String> fs = new ArrayList<>();
        listar(proyecto(p), "", fs);
        if (marca.exists()) {
            String m = leerTodo(new FileInputStream(marca)).trim();
            if (fs.contains(m)) return m;
        }
        for (String c : new String[] {p + ".duna", p + "/" + p + ".duna", "main.duna"}) if (fs.contains(c)) return c;
        for (String f : fs) if (f.endsWith(".duna")) return f;
        return fs.isEmpty() ? "" : fs.get(0);
    }

    // ---------------------------------------------------------------- ejemplos

    private void copiarAsset(String desde, File hacia) throws IOException {
        AssetManager a = getAssets();
        String[] hijos = a.list(desde);
        if (hijos == null || hijos.length == 0) {
            hacia.getParentFile().mkdirs();
            try (InputStream in = a.open(desde); OutputStream o = new FileOutputStream(hacia)) {
                byte[] b = new byte[65536];
                for (int n; (n = in.read(b)) > 0; ) o.write(b, 0, n);
            }
            return;
        }
        for (String h : hijos) copiarAsset(desde + "/" + h, new File(hacia, h));
    }

    // Las carpetas de ejemplos vecinas que usa un ejemplo: use "../bastion/luz.duna".
    private List<String> vecinas(File dir) throws IOException {
        List<String> fs = new ArrayList<>(), salida = new ArrayList<>();
        listar(dir, "", fs);
        Pattern use = Pattern.compile("use\\s+\"\\.\\./([^/\"]+)/");
        for (String f : fs) {
            Matcher m = use.matcher(leerTodo(new FileInputStream(new File(dir, f))));
            while (m.find()) if (!salida.contains(m.group(1))) salida.add(m.group(1));
        }
        return salida;
    }

    private String libre(String base) {
        String n = base;
        for (int k = 2; new File(raiz, n).exists(); k++) n = base + "_" + k;
        return n;
    }

    // ---------------------------------------------------------------- correr y compartir

    private File empaquetar(String p) throws IOException {
        File dir = proyecto(p);
        File envio = new File(getCacheDir(), "envio");
        borrarTodo(envio);
        envio.mkdirs();
        File zip = new File(envio, p + ".zip");
        List<String> fs = new ArrayList<>();
        listar(dir, "", fs);
        try (ZipOutputStream z = new ZipOutputStream(new FileOutputStream(zip))) {
            for (String f : fs) {
                z.putNextEntry(new ZipEntry(f));
                try (InputStream in = new FileInputStream(new File(dir, f))) {
                    byte[] b = new byte[65536];
                    for (int n; (n = in.read(b)) > 0; ) z.write(b, 0, n);
                }
                z.closeEntry();
            }
        }
        return zip;
    }

    // La caché de paquetes, de todos los proyectos: files/paquetes/ruta@versión.
    private Paquetes gestor(String p) throws IOException {
        return new Paquetes(proyecto(p), new File(getFilesDir(), "paquetes"), new Paquetes.Web(espanol()), espanol());
    }

    private Uri uri(File zip) { return Uri.parse("content://" + Archivos.AUTORIDAD + "/" + Uri.encode(zip.getName())); }

    // ---------------------------------------------------------------- el puente

    // Los métodos devuelven "" si salió bien, o el error para mostrar.
    class Puente {
        @JavascriptInterface public String idioma() { return espanol() ? "es" : "en"; }

        @JavascriptInterface public String proyectos() {
            List<String> ps = new ArrayList<>();
            File[] hijos = raiz.listFiles();
            if (hijos != null) for (File h : hijos) if (h.isDirectory()) ps.add(h.getName());
            Collections.sort(ps, String.CASE_INSENSITIVE_ORDER);
            return json(ps);
        }

        @JavascriptInterface public String archivos(String p) {
            List<String> fs = new ArrayList<>();
            try { listar(proyecto(p), "", fs); } catch (IOException ignorado) { }
            return json(fs);
        }

        @JavascriptInterface public String carpetas(String p) {
            List<String> cs = new ArrayList<>();
            try { listarCarpetas(proyecto(p), "", cs); } catch (IOException ignorado) { }
            return json(cs);
        }

        @JavascriptInterface public String crearCarpeta(String p, String c) {
            try {
                File a = archivo(p, c);
                if (a.exists()) return tr("ya existe ", "already exists: ") + c;
                return a.mkdirs() ? "" : tr("no pude crear ", "could not create ") + c;
            } catch (IOException e) { return e.getMessage(); }
        }

        // Una carpeta con todo lo que tiene; el proyecto tiene que quedar con algún archivo.
        @JavascriptInterface public String borrarCarpeta(String p, String c) {
            try {
                File a = archivo(p, c);
                if (!a.isDirectory()) return tr("no es una carpeta: ", "not a folder: ") + c;
                List<String> fs = new ArrayList<>();
                listar(proyecto(p), "", fs);
                boolean quedaAlgo = false;
                for (String f : fs) if (!f.startsWith(c + "/")) quedaAlgo = true;
                if (!quedaAlgo) return tr("un proyecto necesita al menos un archivo", "a project needs at least one file");
                borrarTodo(a);
                return "";
            } catch (IOException e) { return e.getMessage(); }
        }

        @JavascriptInterface public String leer(String p, String f) {
            try { return leerTodo(new FileInputStream(archivo(p, f))); } catch (IOException e) { return ""; }
        }

        @JavascriptInterface public String escribir(String p, String f, String texto) {
            try { escribirTodo(archivo(p, f), texto); return ""; } catch (IOException e) { return e.getMessage(); }
        }

        @JavascriptInterface public String principal(String p) {
            try { return Editor.this.principal(p); } catch (IOException e) { return ""; }
        }

        @JavascriptInterface public String elegirPrincipal(String p, String f) {
            try { escribirTodo(new File(proyecto(p), ".principal"), f); return ""; } catch (IOException e) { return e.getMessage(); }
        }

        @JavascriptInterface public String crearProyecto(String p) {
            try {
                File dir = proyecto(p);
                if (dir.exists()) return tr("ya existe el proyecto ", "there is already a project ") + p;
                escribirTodo(new File(dir, p + ".duna"), tr(
                        "// " + p + ": toca ▶ para correrlo.\n\ninit {\n    print(\"¡Hola desde Duna!\")\n}\n",
                        "// " + p + ": tap ▶ to run it.\n\ninit {\n    print(\"Hello from Duna!\")\n}\n"));
                return "";
            } catch (IOException e) { return e.getMessage(); }
        }

        @JavascriptInterface public String crearArchivo(String p, String f) {
            try {
                File a = archivo(p, f);
                if (a.exists()) return tr("ya existe ", "already exists: ") + f;
                escribirTodo(a, "");
                return "";
            } catch (IOException e) { return e.getMessage(); }
        }

        @JavascriptInterface public String renombrar(String p, String f, String nuevo) {
            try {
                File a = archivo(p, f), b = archivo(p, nuevo);
                if (b.exists()) return tr("ya existe ", "already exists: ") + nuevo;
                if (b.getCanonicalPath().startsWith(a.getCanonicalPath() + File.separator))
                    return tr("no se puede mover una carpeta dentro de sí misma", "cannot move a folder into itself");
                String antes = Editor.this.principal(p);
                b.getParentFile().mkdirs();
                if (!a.renameTo(b)) return tr("no pude renombrar ", "could not rename ") + f;
                // El principal se mueve con él (o con su carpeta).
                if (antes.equals(f)) escribirTodo(new File(proyecto(p), ".principal"), nuevo);
                else if (antes.startsWith(f + "/"))
                    escribirTodo(new File(proyecto(p), ".principal"), nuevo + antes.substring(f.length()));
                return "";
            } catch (IOException e) { return e.getMessage(); }
        }

        @JavascriptInterface public String borrar(String p, String f) {
            try {
                List<String> fs = new ArrayList<>();
                listar(proyecto(p), "", fs);
                if (fs.size() <= 1) return tr("un proyecto necesita al menos un archivo", "a project needs at least one file");
                return archivo(p, f).delete() ? "" : tr("no pude borrar ", "could not delete ") + f;
            } catch (IOException e) { return e.getMessage(); }
        }

        @JavascriptInterface public String borrarProyecto(String p) {
            try { borrarTodo(proyecto(p)); return ""; } catch (IOException e) { return e.getMessage(); }
        }

        @JavascriptInterface public String ejemplos() {
            try {
                List<String> xs = new ArrayList<>();
                for (String n : getAssets().list("ejemplos")) xs.add(n.replace(".duna", ""));
                Collections.sort(xs);
                return json(xs);
            } catch (IOException e) { return "[]"; }
        }

        // Copia un ejemplo como proyecto nuevo y devuelve su nombre (o "!" y el error).
        // Un ejemplo de varios archivos queda en su carpeta, junto con las carpetas de
        // los otros ejemplos que usa.
        @JavascriptInterface public String copiarEjemplo(String n) {
            try {
                String p = libre(n);
                File dir = proyecto(p);
                boolean esArchivo = Arrays.asList(getAssets().list("ejemplos")).contains(n + ".duna");
                if (esArchivo) {
                    copiarAsset("ejemplos/" + n + ".duna", new File(dir, n + ".duna"));
                    escribirTodo(new File(dir, ".principal"), n + ".duna");
                } else {
                    copiarAsset("ejemplos/" + n, new File(dir, n));
                    for (String v : vecinas(new File(dir, n)))
                        if (!new File(dir, v).exists()) copiarAsset("ejemplos/" + v, new File(dir, v));
                    escribirTodo(new File(dir, ".principal"), n + "/" + n + ".duna");
                }
                return p;
            } catch (IOException e) { return "!" + e.getMessage(); }
        }

        @JavascriptInterface public String correr(String p, boolean optimizar) {
            try {
                File zip = empaquetar(p);
                Intent i = new Intent(Intent.ACTION_VIEW);
                i.setComponent(new ComponentName(EJECUTOR, "org.duna.ejecutor.Lanzador"));
                i.setDataAndType(uri(zip), "application/zip");
                i.putExtra("principal", Editor.this.principal(p));
                i.putExtra("optimizar", optimizar);
                i.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
                startActivity(i);
                return "";
            } catch (ActivityNotFoundException e) {
                return tr("Para correr programas hace falta el ejecutor de Duna (duna-ejecutor.apk).",
                        "Running programs needs the Duna runner (duna-ejecutor.apk).");
            } catch (IOException e) { return e.getMessage(); }
        }

        // Pide revisar el proyecto; la respuesta llega a recibirErrores(id, lista).
        // Devuelve false si no hay ejecutor con quien revisar.
        @JavascriptInterface public boolean revisar(String p, int id) {
            Messenger r = revisor;
            if (r == null) return false;
            try {
                List<String> fs = new ArrayList<>();
                listar(proyecto(p), "", fs);
                List<String> duna = new ArrayList<>(), textos = new ArrayList<>();
                for (String f : fs) {
                    // Los .duna, y duna.toml y duna.lock (los de vendor/ también: los paquetes).
                    if (!f.endsWith(".duna") && !f.endsWith("duna.toml") && !f.endsWith("duna.lock")) continue;
                    duna.add(f);
                    textos.add(leerTodo(new FileInputStream(archivo(p, f))));
                }
                Bundle b = new Bundle();
                b.putStringArray("archivos", duna.toArray(new String[0]));
                b.putStringArray("textos", textos.toArray(new String[0]));
                b.putString("principal", Editor.this.principal(p));
                b.putString("idioma", espanol() ? "es" : "en");
                b.putInt("id", id);
                Message m = Message.obtain(null, 1);
                m.setData(b);
                m.replyTo = respuestas;
                r.send(m);
                return true;
            } catch (IOException | RemoteException e) {
                return false;
            }
        }

        // Las dependencias directas del proyecto ("ruta versión"), de su duna.toml.
        @JavascriptInterface public String dependencias(String p) {
            try { return json(gestor(p).dependencias()); } catch (IOException e) { return "[]"; }
        }

        // add, remove, update o sync, en otro hilo; el resultado llega a
        // recibirPaquetes(["ok" o "error", texto]).
        @JavascriptInterface public void paquetes(String p, String accion, String arg) {
            hiloPaquetes.execute(() -> {
                List<String> r = new ArrayList<>();
                try {
                    String s = gestor(p).hacer(accion, arg);
                    r.add("ok");
                    r.add(s);
                } catch (IOException | RuntimeException e) {
                    r.add("error");
                    r.add(String.valueOf(e.getMessage()));
                }
                String js = "window.recibirPaquetes && recibirPaquetes(" + json(r) + ")";
                runOnUiThread(() -> web.evaluateJavascript(js, null));
            });
        }

        // El tutorial, en assets/tutorial (o assets/tutorial-en si el teléfono no está en
        // español): los capítulos (y su README como índice).
        private String carpetaTutorial() { return espanol() ? "tutorial" : "tutorial-en"; }

        @JavascriptInterface public String tutorial() {
            try {
                List<String> xs = new ArrayList<>();
                for (String n : getAssets().list(carpetaTutorial())) if (n.endsWith(".md")) xs.add(n);
                Collections.sort(xs);
                return json(xs);
            } catch (IOException e) { return "[]"; }
        }

        @JavascriptInterface public String licencias() {
            try { return leerTodo(getAssets().open("licencias.txt")); } catch (IOException e) { return e.getMessage(); }
        }

        @JavascriptInterface public String leerTutorial(String c) {
            try { return leerTodo(getAssets().open(carpetaTutorial() + "/" + c)); } catch (IOException e) { return ""; }
        }

        // Un programa del tutorial al proyecto «tutorial», como archivo principal.
        @JavascriptInterface public String probar(String f, String codigo) {
            try {
                escribirTodo(archivo("tutorial", f), codigo);
                escribirTodo(new File(proyecto("tutorial"), ".principal"), f);
                return "";
            } catch (IOException e) { return e.getMessage(); }
        }

        @JavascriptInterface public String compartir(String p) {
            try {
                File zip = empaquetar(p);
                Intent i = new Intent(Intent.ACTION_SEND);
                i.setType("application/zip");
                i.putExtra(Intent.EXTRA_STREAM, uri(zip));
                i.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
                startActivity(Intent.createChooser(i, p + ".zip"));
                return "";
            } catch (IOException e) { return e.getMessage(); }
        }
    }
}
