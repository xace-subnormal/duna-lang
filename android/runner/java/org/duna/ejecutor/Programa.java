package org.duna.ejecutor;

import android.graphics.Color;
import android.graphics.Typeface;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.text.InputType;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.RelativeLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.nio.charset.StandardCharsets;

import org.libsdl.app.SDLActivity;

// Corre un programa de Duna (en su propio proceso, ":programa"). La superficie de SDL
// queda debajo; encima, una consola con lo que imprime el programa y una línea para
// escribirle. Mientras el programa tiene una ventana abierta, la consola se oculta.
// Al cerrar la actividad se termina el proceso: el siguiente programa empieza limpio.
public class Programa extends SDLActivity {
    static final String RUTA = "ruta", LIB = "lib", IDIOMA = "idioma", OPTIMIZAR = "optimizar";
    static final int MAX_TEXTO = 200_000;

    private static Programa activa;
    private static final Handler ui = new Handler(Looper.getMainLooper());
    private LinearLayout consola;
    private TextView texto;
    private ScrollView desplazar;
    private EditText linea;

    static native void nativeEntrada(byte[] linea);

    @Override
    protected String[] getLibraries() {
        return new String[] {"c++_shared", "SDL3", "main"};
    }

    @Override
    protected String[] getArguments() {
        return new String[] {
            getIntent().getStringExtra(RUTA),
            getIntent().getStringExtra(LIB),
            getIntent().getStringExtra(IDIOMA),
            getCacheDir().getAbsolutePath(),
            getIntent().getBooleanExtra(OPTIMIZAR, true) ? "2" : "0",
        };
    }

    @Override
    protected void onCreate(Bundle guardado) {
        super.onCreate(guardado);
        activa = this;
        if (mLayout == null) return;  // SDL no pudo arrancar: ya mostró su error

        texto = new TextView(this);
        texto.setTypeface(Typeface.MONOSPACE);
        texto.setTextColor(Color.rgb(230, 230, 220));
        texto.setTextSize(13);
        texto.setTextIsSelectable(true);
        texto.setPadding(16, 16, 16, 16);
        desplazar = new ScrollView(this);
        desplazar.addView(texto);

        linea = new EditText(this);
        linea.setSingleLine(true);
        linea.setTypeface(Typeface.MONOSPACE);
        linea.setTextColor(Color.WHITE);
        linea.setHintTextColor(Color.GRAY);
        linea.setHint(espanol() ? "escribe una línea (Line)" : "type a line (Line)");
        linea.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        linea.setImeOptions(EditorInfo.IME_ACTION_SEND);
        linea.setOnEditorActionListener((v, accion, evento) -> {
            boolean enter = evento != null && evento.getKeyCode() == KeyEvent.KEYCODE_ENTER
                    && evento.getAction() == KeyEvent.ACTION_DOWN;
            if (accion != EditorInfo.IME_ACTION_SEND && !enter) return false;
            String s = linea.getText().toString();
            linea.setText("");
            agregar(s + "\n");
            nativeEntrada((s + "\n").getBytes(StandardCharsets.UTF_8));
            return true;
        });

        consola = new LinearLayout(this);
        consola.setOrientation(LinearLayout.VERTICAL);
        consola.setBackgroundColor(Color.rgb(18, 18, 24));
        consola.addView(desplazar, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f));
        consola.addView(linea, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));
        consola.setGravity(Gravity.TOP);
        // La línea de entrada toma el foco solo si la tocan (no abre el teclado sola).
        consola.setFocusableInTouchMode(true);
        consola.requestFocus();
        mLayout.addView(consola, new RelativeLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT));
    }

    private void agregar(String s) {
        if (texto == null) return;
        texto.append(s);
        CharSequence t = texto.getText();
        if (t.length() > MAX_TEXTO) texto.setText(t.subSequence(t.length() - MAX_TEXTO / 2, t.length()));
        desplazar.post(() -> desplazar.fullScroll(View.FOCUS_DOWN));
    }

    // Desde libmain.so (otros hilos).
    static void salida(byte[] b) {
        String s = new String(b, StandardCharsets.UTF_8);
        ui.post(() -> { if (activa != null) activa.agregar(s); });
    }

    static void ventana(boolean abierta) {
        ui.post(() -> {
            if (activa == null || activa.consola == null) return;
            activa.consola.setVisibility(abierta ? View.GONE : View.VISIBLE);
            if (abierta) {  // el teclado y las teclas, para la ventana del programa
                InputMethodManager imm = (InputMethodManager) activa.getSystemService(INPUT_METHOD_SERVICE);
                imm.hideSoftInputFromWindow(activa.linea.getWindowToken(), 0);
                activa.linea.clearFocus();
                if (mSurface != null) mSurface.requestFocus();
            }
        });
    }

    static void fin(int codigo) {
        ui.post(() -> {
            if (activa == null || activa.consola == null) return;
            activa.consola.setVisibility(View.VISIBLE);
            activa.linea.setEnabled(false);
            activa.agregar("\n— " + activa.terminado(codigo) + " —\n");
        });
    }

    // Sin recursos: los textos de la consola, según el idioma del programa.
    private boolean espanol() { return !"en".equals(getIntent().getStringExtra(IDIOMA)); }

    private String terminado(int codigo) {
        if (codigo == 0) return espanol() ? "el programa terminó" : "the program finished";
        return String.format(espanol() ? "el programa terminó con código %d" : "the program exited with code %d", codigo);
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();
        android.os.Process.killProcess(android.os.Process.myPid());
    }
}
