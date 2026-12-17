package org.duna.ejecutor;

import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.res.AssetManager;
import android.os.Bundle;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.IBinder;
import android.os.Message;
import android.os.Messenger;
import android.os.RemoteException;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;

// Revisa programas para el IDE, sin correrlos: los errores y avisos de dunac (como
// `dunac check --json`), en su propio proceso (":revisor"), con el mismo dunac que
// corre los programas. Solo lo pueden usar apps firmadas con la misma llave (el
// permiso io.github.xace_subnormal.duna.permiso.REVISAR).
//
// El pedido es un Message con un Bundle: "archivos" y "textos" (las rutas dentro del
// proyecto y su contenido), "principal" (desde cuál se revisa), "idioma" y un "id"
// que vuelve en la respuesta. La respuesta lleva "id" y "json": una lista de
// {file, line, start, end, severity, message}, con file relativo al proyecto.
public class Revisor extends Service {
    private Messenger messenger;
    private Handler trabajo;
    private File dir, lib;
    private static boolean cargada;

    static native byte[] revisar(String ruta, String lib, String idioma);

    @Override
    public void onCreate() {
        super.onCreate();
        if (!cargada) {
            System.loadLibrary("c++_shared");
            System.loadLibrary("main");
            cargada = true;
        }
        dir = new File(getCacheDir(), "revision");
        lib = new File(getFilesDir(), "lib");
        HandlerThread h = new HandlerThread("revisor");
        h.start();
        trabajo = new Handler(h.getLooper(), this::atender);
        messenger = new Messenger(trabajo);
    }

    @Override
    public IBinder onBind(Intent i) { return messenger.getBinder(); }

    private boolean atender(Message m) {
        // Si llegaron pedidos nuevos mientras se revisaba, solo importa el último.
        if (trabajo.hasMessages(1)) return true;
        Bundle b = m.getData();
        Bundle r = new Bundle();
        r.putInt("id", b.getInt("id"));
        try {
            prepararLib(this, lib);
            borrar(dir);
            String[] archivos = b.getStringArray("archivos"), textos = b.getStringArray("textos");
            for (int i = 0; i < archivos.length; i++) {
                File f = new File(dir, archivos[i]);
                if (!f.getCanonicalPath().startsWith(dir.getCanonicalPath() + File.separator)) continue;
                f.getParentFile().mkdirs();
                try (OutputStream o = new FileOutputStream(f)) {
                    o.write(textos[i].getBytes(StandardCharsets.UTF_8));
                }
            }
            String json = new String(revisar(new File(dir, b.getString("principal")).getPath(), lib.getPath(),
                    b.getString("idioma", "es")), StandardCharsets.UTF_8);
            // Las rutas, relativas al proyecto (las de lib/ quedan como están).
            r.putString("json", json.replace(dir.getPath() + "/", ""));
        } catch (IOException e) {
            r.putString("json", "[]");
        }
        Message respuesta = Message.obtain(null, 2);
        respuesta.setData(r);
        try {
            if (m.replyTo != null) m.replyTo.send(respuesta);
        } catch (RemoteException ignorado) {
        }
        return true;
    }

    // La biblioteca estándar en files/lib (la copia una vez por versión instalada).
    static synchronized void prepararLib(Context c, File lib) throws IOException {
        File marca = new File(lib, ".version");
        String version;
        try {
            version = String.valueOf(c.getPackageManager().getPackageInfo(c.getPackageName(), 0).lastUpdateTime);
        } catch (Exception e) {
            version = "?";
        }
        if (marca.exists() && version.equals(new String(java.nio.file.Files.readAllBytes(marca.toPath()), StandardCharsets.UTF_8)))
            return;
        borrar(lib);
        copiarAssets(c.getAssets(), "lib", lib);
        try (OutputStream o = new FileOutputStream(marca)) {
            o.write(version.getBytes(StandardCharsets.UTF_8));
        }
    }

    static void copiarAssets(AssetManager a, String desde, File hacia) throws IOException {
        String[] hijos = a.list(desde);
        if (hijos == null || hijos.length == 0) {
            hacia.getParentFile().mkdirs();
            try (InputStream in = a.open(desde); OutputStream out = new FileOutputStream(hacia)) {
                byte[] buf = new byte[65536];
                for (int n; (n = in.read(buf)) > 0; ) out.write(buf, 0, n);
            }
            return;
        }
        hacia.mkdirs();
        for (String h : hijos) copiarAssets(a, desde + "/" + h, new File(hacia, h));
    }

    static void borrar(File f) {
        File[] hijos = f.listFiles();
        if (hijos != null) for (File h : hijos) borrar(h);
        f.delete();
    }
}
