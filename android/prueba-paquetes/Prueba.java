import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Arrays;
import java.util.List;

import org.duna.ide.Paquetes;

// Corre Paquetes (el de la app) en una PC, con los paquetes en archivos: <base>/<ruta>.tags
// (un tag por línea) y <base>/<ruta>@<versión>.tar.gz (de git archive, como los de GitHub),
// o con <base> = web, de verdad (Paquetes.Web).
//   java Prueba <base> <cache> <proyecto> <acción> [arg]
public class Prueba {
    public static void main(String[] a) throws Exception {
        File base = new File(a[0]);
        Paquetes.Fuente f = a[0].equals("web") ? new Paquetes.Web(false) : new Paquetes.Fuente() {
            @Override public List<String> tags(String ruta) throws IOException {
                File t = new File(base, ruta + ".tags");
                if (!t.exists()) throw new IOException("no pude leer las versiones de " + ruta);
                return Arrays.asList(new String(Files.readAllBytes(t.toPath()), StandardCharsets.UTF_8).trim().split("\n"));
            }
            @Override public InputStream tarball(String ruta, String v) throws IOException {
                return new FileInputStream(new File(base, ruta + "@" + v + ".tar.gz"));
            }
        };
        try {
            System.out.print(new Paquetes(new File(a[2]), new File(a[1]), f, false).hacer(a[3], a.length > 4 ? a[4] : ""));
        } catch (IOException e) {
            System.out.println("ERROR: " + e.getMessage());
            System.exit(1);
        }
    }
}
