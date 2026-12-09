package org.duna.ide;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.TreeMap;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import java.util.zip.GZIPInputStream;

// Los paquetes en el IDE: lo mismo que dunac pkg (src/paquetes.cpp), con los mismos
// duna.toml, duna.lock y hash, pero sin git. Las versiones salen de los tags del
// repositorio (el protocolo HTTP de git, que da cualquier servidor) y cada versión
// se baja como .tar.gz (de github.com, gitlab.com o codeberg.org). En el IDE los
// paquetes siempre quedan en vendor/: así viajan con el proyecto al ejecutor.
//
// Java puro (sin clases de Android), para probarlo también en una PC.
public class Paquetes {
    // De dónde salen los paquetes: Web en el teléfono; otra en las pruebas.
    public interface Fuente {
        List<String> tags(String ruta) throws IOException;            // los nombres de los tags
        InputStream tarball(String ruta, String version) throws IOException;  // .tar.gz, con una carpeta arriba
    }

    private final File proyecto, cache;
    private final Fuente fuente;
    private final boolean es;
    private final StringBuilder salida = new StringBuilder();

    public Paquetes(File proyecto, File cache, Fuente fuente, boolean espanol) {
        this.proyecto = proyecto;
        this.cache = cache;
        this.fuente = fuente;
        this.es = espanol;
    }

    private String tr(String a, String b) { return es ? a : b; }

    // ---------------------------------------------------------------- operaciones

    // add, remove, update, sync y vendor, como dunac pkg; devuelve lo que cambió.
    public String hacer(String accion, String arg) throws IOException {
        Manifiesto m = leerManifiesto(new File(proyecto, "duna.toml"), true);
        Map<String, String[]> lock = leerLock(new File(proyecto, "duna.lock"));
        boolean cambio = false;
        switch (accion) {
            case "add": {
                String ruta = arg.trim(), ver = "";
                int at = ruta.indexOf('@');
                if (at >= 0) {
                    ver = ruta.substring(at + 1);
                    ruta = ruta.substring(0, at);
                }
                if (!rutaValida(ruta))
                    throw new IOException(tr("ruta de paquete no válida: ", "invalid package path: ") + ruta + "\n"
                            + tr("se escribe como github.com/usuario/repositorio", "it is written like github.com/user/repository"));
                if (ver.isEmpty()) {
                    List<long[]> vs = versiones(ruta);
                    ver = texto(vs.get(vs.size() - 1));
                } else {
                    long[] v = version(ver);
                    if (v == null) throw new IOException(tr("versión no válida: '", "invalid version: '") + ver + tr("' (se escribe v1.2.3)", "' (it is written v1.2.3)"));
                    ver = texto(v);
                }
                m.deps.put(ruta, ver);
                cambio = true;
                break;
            }
            case "remove":
                if (m.deps.remove(arg) == null) throw new IOException(arg + tr(" no está en [deps]", " is not in [deps]"));
                cambio = true;
                break;
            case "update":
                for (Map.Entry<String, String> d : m.deps.entrySet()) {
                    if (m.replace.containsKey(d.getKey())) continue;
                    long[] cur = version(d.getValue()), mejor = cur;
                    for (long[] v : versiones(d.getKey()))
                        if (v[0] == cur[0] && comparar(mejor, v) < 0) mejor = v;
                    if (comparar(cur, mejor) < 0) {
                        d.setValue(texto(mejor));
                        cambio = true;
                    }
                }
                break;
            case "sync":
            case "vendor":
                break;
            default:
                throw new IOException(accion);
        }
        Map<String, String[]> nuevo = elegir(m, lock);
        for (Map.Entry<String, String[]> e : nuevo.entrySet()) {
            String[] viejo = lock.get(e.getKey());
            if (viejo == null) salida.append("+ ").append(e.getKey()).append(' ').append(e.getValue()[0]).append('\n');
            else if (!viejo[0].equals(e.getValue()[0]))
                salida.append(e.getKey()).append(' ').append(viejo[0]).append(" -> ").append(e.getValue()[0])
                        .append(version(viejo[0])[0] != version(e.getValue()[0])[0]
                                ? tr(" (otra versión mayor: puede no ser compatible)", " (another major version: it may not be compatible)") : "")
                        .append('\n');
        }
        for (Map.Entry<String, String[]> e : lock.entrySet())
            if (!nuevo.containsKey(e.getKey())) salida.append("- ").append(e.getKey()).append(' ').append(e.getValue()[0]).append('\n');
        if (cambio) escribir(new File(proyecto, "duna.toml"), m.formato());
        escribir(new File(proyecto, "duna.lock"), formatoLock(nuevo));
        // vendor/: los paquetes, sin versión en la ruta, y la copia de duna.lock.
        File vendor = new File(proyecto, "vendor");
        borrar(vendor);
        if (!nuevo.isEmpty()) {
            for (Map.Entry<String, String[]> e : nuevo.entrySet())
                copiar(carpeta(e.getKey(), e.getValue()[0]), new File(vendor, e.getKey()));
            escribir(new File(vendor, "duna.lock"), formatoLock(nuevo));
        }
        if (salida.length() == 0) salida.append(tr("todo al día\n", "all up to date\n"));
        return salida.toString();
    }

    // Las dependencias directas, "ruta versión", para mostrarlas.
    public List<String> dependencias() throws IOException {
        List<String> r = new ArrayList<>();
        File f = new File(proyecto, "duna.toml");
        if (!f.exists()) return r;
        for (Map.Entry<String, String> d : leerManifiesto(f, false).deps.entrySet()) r.add(d.getKey() + " " + d.getValue());
        return r;
    }

    // La selección de versión mínima (como selectVersions en paquetes.cpp).
    private Map<String, String[]> elegir(Manifiesto m, Map<String, String[]> lock) throws IOException {
        Map<String, long[]> sel = new TreeMap<>();
        Map<String, String> hashes = new HashMap<>();
        Set<String> vistos = new HashSet<>();
        List<String[]> pendientes = new ArrayList<>();
        for (Map.Entry<String, String> d : m.deps.entrySet()) pendientes.add(new String[] {d.getKey(), d.getValue(), "duna.toml"});
        Map<String, List<String[]>> pedidos = new TreeMap<>();  // ruta → (versión, quién la pide)
        while (!pendientes.isEmpty()) {
            String[] x = pendientes.remove(pendientes.size() - 1);
            String ruta = x[0];
            long[] v = version(x[1]);
            if (!rutaValida(ruta)) throw new IOException(tr("ruta de paquete no válida: ", "invalid package path: ") + ruta);
            if (v == null)
                throw new IOException(tr("versión no válida para ", "invalid version for ") + ruta + ": '" + x[1] + tr("' (se escribe v1.2.3)", "' (it is written v1.2.3)"));
            String clave = ruta + "@" + texto(v);
            pedidos.computeIfAbsent(ruta, k -> new ArrayList<>()).add(new String[] {texto(v), x[2]});
            if (!vistos.add(clave)) continue;
            File dir;
            if (m.replace.containsKey(ruta)) {
                throw new IOException(tr("[replace] no se puede usar en el IDE: ", "[replace] cannot be used in the IDE: ") + ruta);
            } else {
                String[] l = lock.get(ruta);
                String esperado = l != null && l[0].equals(texto(v)) ? l[1] : "";
                hashes.put(clave, bajar(ruta, texto(v), esperado));
                dir = carpeta(ruta, texto(v));
            }
            File toml = new File(dir, "duna.toml");
            if (toml.exists()) {
                Manifiesto dm = leerManifiesto(toml, false);
                for (Map.Entry<String, String> d : dm.deps.entrySet()) pendientes.add(new String[] {d.getKey(), d.getValue(), clave});
            }
        }
        // Versiones mayores (como en paquetes.cpp): si se piden dos distintas, vale la
        // del duna.toml del proyecto, con un aviso; si no hay una ahí, es un error.
        for (Map.Entry<String, List<String[]>> e : pedidos.entrySet()) {
            String ruta = e.getKey();
            TreeMap<String, String> quien = new TreeMap<>((a, b) -> {  // "versión quién", en orden de versión
                int c = comparar(version(a.split(" ")[0]), version(b.split(" ")[0]));
                return c != 0 ? c : a.compareTo(b);
            });
            Set<Long> mayores = new HashSet<>();
            for (String[] r : e.getValue()) {
                quien.put(r[0] + " " + r[1], r[0]);
                mayores.add(version(r[0])[0]);
            }
            long mayor = version(e.getValue().get(0)[0])[0];
            if (mayores.size() > 1) {
                long[] mia = m.deps.containsKey(ruta) ? version(m.deps.get(ruta)) : null;
                StringBuilder lista = new StringBuilder();
                for (String q : quien.keySet()) {
                    String[] vq = q.split(" ", 2);
                    if (mia == null || version(vq[0])[0] != mia[0])
                        lista.append("\n    ").append(vq[0]).append(tr(" la pide ", " is required by ")).append(vq[1]);
                }
                if (mia == null)
                    throw new IOException(tr("se piden versiones mayores distintas de ", "different major versions are required of ") + ruta
                            + tr(" (no son compatibles):", " (they are not compatible):") + lista
                            + tr("\n  elige una agregándola, por ejemplo: ", "\n  choose one by adding it, for example: ") + ruta + "@" + quien.lastEntry().getValue());
                mayor = mia[0];
                salida.append(tr("aviso: ", "warning: ")).append(ruta).append(tr(" queda en la versión mayor v", " stays at major version v")).append(mayor)
                        .append(tr(" (la de duna.toml), pero otros paquetes piden otra; pueden no compilar:", " (the one in duna.toml), but other packages require another; they may not build:"))
                        .append(lista).append('\n');
            }
            for (String[] r : e.getValue()) {
                long[] v = version(r[0]);
                if (v[0] == mayor && (!sel.containsKey(ruta) || comparar(sel.get(ruta), v) < 0)) sel.put(ruta, v);
            }
        }
        Map<String, String[]> r = new TreeMap<>();
        for (Map.Entry<String, long[]> e : sel.entrySet()) {
            String ver = texto(e.getValue());
            r.put(e.getKey(), new String[] {ver, hashes.get(e.getKey() + "@" + ver)});
        }
        return r;
    }

    // ---------------------------------------------------------------- caché

    private File carpeta(String ruta, String ver) { return new File(cache, ruta + "@" + ver); }

    // Deja ruta@versión en la caché y devuelve su hash (comparado con duna.lock).
    private String bajar(String ruta, String ver, String esperado) throws IOException {
        File dir = carpeta(ruta, ver);
        if (dir.isDirectory()) {
            String h = hash(dir);
            if (!esperado.isEmpty() && !h.equals(esperado))
                throw new IOException(tr("los archivos de ", "the files of ") + ruta + " " + ver
                        + tr(" en la caché no coinciden con duna.lock", " in the cache do not match duna.lock"));
            return h;
        }
        cache.mkdirs();
        File tmp = new File(cache, ".descarga-" + System.nanoTime());
        try {
            try (InputStream in = new GZIPInputStream(fuente.tarball(ruta, ver))) {
                extraer(in, tmp);
            }
            String h = hash(tmp);
            if (!esperado.isEmpty() && !h.equals(esperado))
                throw new IOException(tr("los archivos de ", "the files of ") + ruta + " " + ver
                        + tr(" no coinciden con duna.lock: alguien cambió esa versión", " do not match duna.lock: someone changed that version"));
            dir.getParentFile().mkdirs();
            if (!tmp.renameTo(dir) && !dir.isDirectory())
                throw new IOException(tr("no pude guardar en la caché: ", "could not save to the cache: ") + dir);
            return h;
        } finally {
            borrar(tmp);
        }
    }

    // Un .tar (ustar, con los encabezados pax y GNU para nombres largos), sin su
    // primera carpeta (repo-1.2.3/). Solo archivos y carpetas: los enlaces se saltan,
    // como en el hash.
    static void extraer(InputStream in, File dir) throws IOException {
        dir.mkdirs();
        String canon = dir.getCanonicalPath() + File.separator;
        byte[] h = new byte[512];
        String largo = null;
        while (leer(in, h)) {
            boolean vacio = true;
            for (byte b : h) if (b != 0) { vacio = false; break; }
            if (vacio) break;
            long tam = octal(h, 124, 12);
            char tipo = (char) h[156];
            String nombre = cadena(h, 0, 100);
            if (cadena(h, 257, 5).equals("ustar")) {
                String pre = cadena(h, 345, 155);
                if (!pre.isEmpty()) nombre = pre + "/" + nombre;
            }
            byte[] datos = null;
            if (tipo == 'x' || tipo == 'L' || tipo == 'g') {
                datos = new byte[(int) tam];
                if (!leer(in, datos)) throw new IOException("tar");
                saltar(in, (512 - tam % 512) % 512);
                if (tipo == 'L') largo = new String(datos, StandardCharsets.UTF_8).replace("\0", "");
                if (tipo == 'x') {  // registros "largo clave=valor\n"
                    String s = new String(datos, StandardCharsets.UTF_8);
                    for (String reg : s.split("\n")) {
                        int sp = reg.indexOf(' '), eq = reg.indexOf('=');
                        if (sp > 0 && eq > sp && reg.substring(sp + 1, eq).equals("path")) largo = reg.substring(eq + 1);
                    }
                }
                continue;
            }
            if (largo != null) {
                nombre = largo;
                largo = null;
            }
            int barra = nombre.indexOf('/');
            String rel = barra < 0 ? "" : nombre.substring(barra + 1);
            while (rel.endsWith("/")) rel = rel.substring(0, rel.length() - 1);
            File f = new File(dir, rel);
            boolean dentro = !rel.isEmpty() && f.getCanonicalPath().startsWith(canon);
            if (dentro && (tipo == '0' || tipo == '\0' || tipo == '7')) {
                f.getParentFile().mkdirs();
                try (OutputStream o = new FileOutputStream(f)) {
                    copiarN(in, o, tam);
                }
            } else {
                if (dentro && tipo == '5') f.mkdirs();
                saltar(in, tam);
            }
            saltar(in, (512 - tam % 512) % 512);
        }
    }

    private static boolean leer(InputStream in, byte[] b) throws IOException {
        int n = 0;
        while (n < b.length) {
            int k = in.read(b, n, b.length - n);
            if (k < 0) return false;
            n += k;
        }
        return true;
    }

    private static void saltar(InputStream in, long n) throws IOException {
        byte[] b = new byte[8192];
        while (n > 0) {
            int k = in.read(b, 0, (int) Math.min(b.length, n));
            if (k < 0) throw new IOException("tar");
            n -= k;
        }
    }

    private static void copiarN(InputStream in, OutputStream o, long n) throws IOException {
        byte[] b = new byte[65536];
        while (n > 0) {
            int k = in.read(b, 0, (int) Math.min(b.length, n));
            if (k < 0) throw new IOException("tar");
            o.write(b, 0, k);
            n -= k;
        }
    }

    private static String cadena(byte[] h, int desde, int largo) {
        int fin = desde;
        while (fin < desde + largo && h[fin] != 0) fin++;
        return new String(h, desde, fin - desde, StandardCharsets.UTF_8);
    }

    private static long octal(byte[] h, int desde, int largo) {
        long r = 0;
        for (int i = desde; i < desde + largo; i++) {
            if (h[i] >= '0' && h[i] <= '7') r = r * 8 + (h[i] - '0');
            else if (r > 0 || (h[i] != ' ' && h[i] != 0)) break;
        }
        return r;
    }

    // ---------------------------------------------------------------- hash

    // h1:<sha256 de las líneas "sha256  ruta" ordenadas>, como dirHash en paquetes.cpp.
    public static String hash(File dir) throws IOException {
        List<String[]> archivos = new ArrayList<>();
        juntar(dir, "", archivos);
        Collections.sort(archivos, (a, b) -> {
            int c = compararBytes(a[0], b[0]);
            return c != 0 ? c : a[1].compareTo(b[1]);
        });
        StringBuilder s = new StringBuilder();
        for (String[] a : archivos) s.append(a[1]).append("  ").append(a[0]).append('\n');
        return "h1:" + sha256(s.toString().getBytes(StandardCharsets.UTF_8));
    }

    private static void juntar(File dir, String pre, List<String[]> salida) throws IOException {
        File[] hijos = dir.listFiles();
        if (hijos == null) return;
        for (File h : hijos) {
            String rel = pre + h.getName();
            if (Files.isSymbolicLink(h.toPath())) continue;
            if (h.isDirectory()) {
                if (!rel.equals(".git")) juntar(h, rel + "/", salida);
            } else if (Files.isRegularFile(h.toPath(), LinkOption.NOFOLLOW_LINKS)) {
                salida.add(new String[] {rel, sha256(Files.readAllBytes(h.toPath()))});
            }
        }
    }

    private static int compararBytes(String a, String b) {
        byte[] x = a.getBytes(StandardCharsets.UTF_8), y = b.getBytes(StandardCharsets.UTF_8);
        for (int i = 0; i < Math.min(x.length, y.length); i++)
            if (x[i] != y[i]) return (x[i] & 0xff) - (y[i] & 0xff);
        return x.length - y.length;
    }

    private static String sha256(byte[] datos) {
        try {
            StringBuilder s = new StringBuilder();
            for (byte b : MessageDigest.getInstance("SHA-256").digest(datos)) s.append(String.format("%02x", b & 0xff));
            return s.toString();
        } catch (NoSuchAlgorithmException e) {
            throw new RuntimeException(e);
        }
    }

    // ---------------------------------------------------------------- versiones y rutas

    private static final Pattern VERSION = Pattern.compile("v?(\\d{1,9})\\.(\\d{1,9})\\.(\\d{1,9})");

    static long[] version(String s) {
        Matcher m = VERSION.matcher(s);
        if (!m.matches()) return null;
        return new long[] {Long.parseLong(m.group(1)), Long.parseLong(m.group(2)), Long.parseLong(m.group(3))};
    }

    static String texto(long[] v) { return "v" + v[0] + "." + v[1] + "." + v[2]; }

    static int comparar(long[] a, long[] b) {
        for (int i = 0; i < 3; i++) if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
        return 0;
    }

    private List<long[]> versiones(String ruta) throws IOException {
        List<long[]> vs = new ArrayList<>();
        for (String t : fuente.tags(ruta)) {
            long[] v = t.startsWith("v") ? version(t) : null;
            if (v != null) vs.add(v);
        }
        if (vs.isEmpty()) throw new IOException(ruta + tr(" no tiene versiones (tags como v1.0.0)", " has no versions (tags like v1.0.0)"));
        Collections.sort(vs, Paquetes::comparar);
        return vs;
    }

    static boolean rutaValida(String p) {
        String[] seg = p.split("/", -1);
        if (seg.length < 2 || !seg[0].contains(".")) return false;
        for (String s : seg) {
            if (s.isEmpty() || s.equals(".") || s.equals("..") || s.startsWith(".") || s.startsWith("-")) return false;
            for (char c : s.toCharArray())
                if (!(c < 128 && (Character.isLetterOrDigit(c) || c == '.' || c == '_' || c == '-'))) return false;
        }
        return true;
    }

    static String identificador(String s) {
        StringBuilder b = new StringBuilder();
        for (char c : s.toCharArray()) b.append(c < 128 && (Character.isLetterOrDigit(c) || c == '_') ? c : '_');
        if (b.length() == 0 || Character.isDigit(b.charAt(0))) b.insert(0, '_');
        return b.toString();
    }

    // ---------------------------------------------------------------- duna.toml y duna.lock

    static class Manifiesto {
        final LinkedHashMap<String, String> paquete = new LinkedHashMap<>(), deps = new LinkedHashMap<>(),
                replace = new LinkedHashMap<>();

        String formato() {
            StringBuilder o = new StringBuilder("[package]\n");
            for (Map.Entry<String, String> e : paquete.entrySet()) o.append(e.getKey()).append(" = ").append(comillas(e.getValue())).append('\n');
            seccion(o, "deps", deps);
            seccion(o, "replace", replace);
            return o.toString();
        }

        private static void seccion(StringBuilder o, String nombre, Map<String, String> kv) {
            if (kv.isEmpty()) return;
            o.append("\n[").append(nombre).append("]\n");
            for (Map.Entry<String, String> e : new TreeMap<>(kv).entrySet())
                o.append(comillas(e.getKey())).append(" = ").append(comillas(e.getValue())).append('\n');
        }

        private static String comillas(String s) {
            return "\"" + s.replace("\\", "\\\\").replace("\"", "\\\"") + "\"";
        }
    }

    // El mismo subconjunto de TOML que parseManifest en paquetes.cpp. Sin duna.toml
    // (y con 'crear'), uno nuevo con el nombre de la carpeta del proyecto.
    private Manifiesto leerManifiesto(File f, boolean crear) throws IOException {
        Manifiesto m = new Manifiesto();
        if (!f.exists()) {
            if (!crear) throw new IOException(tr("no pude leer ", "could not read ") + f.getName());
            m.paquete.put("name", identificador(f.getParentFile().getName()));
            m.paquete.put("version", "v0.1.0");
            return m;
        }
        String[] lineas = new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8).split("\n", -1);
        Map<String, String> sec = null;
        for (int n = 0; n < lineas.length; n++) {
            String l = lineas[n];
            String donde = f.getName() + ":" + (n + 1) + ": ";
            int[] i = {0};
            espacios(l, i);
            if (i[0] == l.length() || l.charAt(i[0]) == '#') continue;
            if (l.charAt(i[0]) == '[') {
                int e = l.indexOf(']', i[0]);
                if (e < 0) throw new IOException(donde + tr("falta ']'", "missing ']'"));
                String s = l.substring(i[0] + 1, e);
                if (s.equals("package")) sec = m.paquete;
                else if (s.equals("deps")) sec = m.deps;
                else if (s.equals("replace")) sec = m.replace;
                else throw new IOException(donde + tr("sección desconocida (son [package], [deps] y [replace])",
                            "unknown section (they are [package], [deps] and [replace])"));
                i[0] = e + 1;
            } else {
                if (sec == null) throw new IOException(donde + tr("falta la sección ([package], [deps] o [replace])", "missing section ([package], [deps] or [replace])"));
                String k;
                if (l.charAt(i[0]) == '"') {
                    k = cadenaToml(l, i);
                    if (k == null) throw new IOException(donde + tr("falta cerrar las comillas", "missing closing quote"));
                } else {
                    StringBuilder b = new StringBuilder();
                    while (i[0] < l.length() && (Character.isLetterOrDigit(l.charAt(i[0])) || "_-./".indexOf(l.charAt(i[0])) >= 0))
                        b.append(l.charAt(i[0]++));
                    k = b.toString();
                    if (k.isEmpty()) throw new IOException(donde + tr("se esperaba clave = \"valor\"", "expected key = \"value\""));
                }
                espacios(l, i);
                if (i[0] == l.length() || l.charAt(i[0]) != '=') throw new IOException(donde + tr("se esperaba clave = \"valor\"", "expected key = \"value\""));
                i[0]++;
                espacios(l, i);
                if (i[0] == l.length() || l.charAt(i[0]) != '"') throw new IOException(donde + tr("el valor va entre comillas", "the value goes in quotes"));
                String v = cadenaToml(l, i);
                if (v == null) throw new IOException(donde + tr("falta cerrar las comillas", "missing closing quote"));
                if (sec.containsKey(k)) throw new IOException(donde + tr("clave repetida", "repeated key"));
                sec.put(k, v);
            }
            espacios(l, i);
            if (i[0] < l.length() && l.charAt(i[0]) != '#') throw new IOException(donde + tr("sobra texto al final de la línea", "extra text at the end of the line"));
        }
        return m;
    }

    private static void espacios(String l, int[] i) {
        while (i[0] < l.length() && (l.charAt(i[0]) == ' ' || l.charAt(i[0]) == '\t' || l.charAt(i[0]) == '\r')) i[0]++;
    }

    private static String cadenaToml(String l, int[] i) {
        StringBuilder b = new StringBuilder();
        for (i[0]++; i[0] < l.length(); i[0]++) {
            char c = l.charAt(i[0]);
            if (c == '"') {
                i[0]++;
                return b.toString();
            }
            if (c == '\\' && i[0] + 1 < l.length()) c = l.charAt(++i[0]);
            b.append(c);
        }
        return null;
    }

    private Map<String, String[]> leerLock(File f) throws IOException {
        Map<String, String[]> r = new TreeMap<>();
        if (!f.exists()) return r;
        int n = 0;
        for (String l : new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8).split("\n")) {
            n++;
            if (l.isEmpty() || l.startsWith("#")) continue;
            String[] p = l.trim().split("\\s+");
            if (p.length != 3 || version(p[1]) == null)
                throw new IOException("duna.lock:" + n + ": " + tr("línea no válida (ruta versión hash)", "invalid line (path version hash)"));
            r.put(p[0], new String[] {p[1], p[2]});
        }
        return r;
    }

    private static String formatoLock(Map<String, String[]> lock) {
        StringBuilder o = new StringBuilder("# dunac pkg\n");
        for (Map.Entry<String, String[]> e : lock.entrySet())
            o.append(e.getKey()).append(' ').append(e.getValue()[0]).append(' ').append(e.getValue()[1]).append('\n');
        return o.toString();
    }

    // ---------------------------------------------------------------- archivos

    private static void escribir(File f, String texto) throws IOException {
        f.getParentFile().mkdirs();
        try (OutputStream o = new FileOutputStream(f)) {
            o.write(texto.getBytes(StandardCharsets.UTF_8));
        }
    }

    static void borrar(File f) {
        File[] hijos = f.listFiles();
        if (hijos != null) for (File h : hijos) if (!Files.isSymbolicLink(h.toPath())) borrar(h); else h.delete();
        f.delete();
    }

    private static void copiar(File desde, File hacia) throws IOException {
        if (desde.isDirectory()) {
            hacia.mkdirs();
            File[] hijos = desde.listFiles();
            if (hijos != null) for (File h : hijos) copiar(h, new File(hacia, h.getName()));
            return;
        }
        try (InputStream in = new FileInputStream(desde); OutputStream o = new FileOutputStream(hacia)) {
            byte[] b = new byte[65536];
            for (int n; (n = in.read(b)) > 0; ) o.write(b, 0, n);
        }
    }

    // ---------------------------------------------------------------- la red

    public static class Web implements Fuente {
        private final boolean es;

        public Web(boolean espanol) { es = espanol; }

        private String tr(String a, String b) { return es ? a : b; }

        private InputStream pedir(String url) throws IOException {
            HttpURLConnection c = (HttpURLConnection) new URL(url).openConnection();
            c.setConnectTimeout(15000);
            c.setReadTimeout(30000);
            c.setRequestProperty("User-Agent", "git/2 (duna)");
            int st = c.getResponseCode();
            // GitHub responde 401 (no 404) por un repositorio que no existe o es privado.
            if (st == 401 || st == 403 || st == 404)
                throw new IOException(tr("no existe (o es privado): ", "does not exist (or is private): ") + url);
            if (st != 200) throw new IOException(url + ": HTTP " + st);
            return c.getInputStream();
        }

        // Los tags, con el protocolo HTTP de git (lo que hace git ls-remote).
        @Override public List<String> tags(String ruta) throws IOException {
            ByteArrayOutputStream b = new ByteArrayOutputStream();
            try (InputStream in = pedir("https://" + ruta + "/info/refs?service=git-upload-pack")) {
                byte[] buf = new byte[65536];
                for (int n; (n = in.read(buf)) > 0; ) b.write(buf, 0, n);
            } catch (IOException e) {
                throw new IOException(tr("no pude leer las versiones de ", "could not read the versions of ") + ruta + "\n" + e.getMessage());
            }
            List<String> r = new ArrayList<>();
            Matcher m = Pattern.compile("refs/tags/([^\\s^\\x00]+)").matcher(new String(b.toByteArray(), StandardCharsets.ISO_8859_1));
            while (m.find()) r.add(m.group(1));
            return r;
        }

        @Override public InputStream tarball(String ruta, String v) throws IOException {
            String[] s = ruta.split("/");
            String repo = s[s.length - 1], resto = ruta.substring(ruta.indexOf('/') + 1);
            String url;
            if (s[0].equals("github.com") && s.length == 3) url = "https://codeload.github.com/" + resto + "/tar.gz/refs/tags/" + v;
            else if (s[0].equals("gitlab.com")) url = "https://gitlab.com/" + resto + "/-/archive/" + v + "/" + repo + "-" + v + ".tar.gz";
            else if (s[0].equals("codeberg.org") && s.length == 3) url = "https://codeberg.org/" + resto + "/archive/" + v + ".tar.gz";
            else throw new IOException(ruta + tr(": en el teléfono, los paquetes vienen de github.com, gitlab.com o codeberg.org",
                        ": on the phone, packages come from github.com, gitlab.com or codeberg.org"));
            try {
                return pedir(url);
            } catch (IOException e) {
                throw new IOException(tr("no pude descargar ", "could not download ") + ruta + " " + v + "\n" + e.getMessage());
            }
        }
    }
}
