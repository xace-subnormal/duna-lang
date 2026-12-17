// Ejecutor de Duna para Android: libmain.so, el punto de entrada que llama
// SDLActivity (SDL_main). Corre `dunac jit` sobre el programa que le pasa la
// actividad Programa, con la salida y la entrada estándar conectadas a la consola de
// la actividad. Un programa por proceso: al terminar, la consola muestra el código de
// salida y el proceso espera a que la actividad se cierre (ella lo mata).
#include <android/log.h>
#include <jni.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <string>

int dunac_main(int argc, char** argv);  // src/main.cpp compilado con -Dmain=dunac_main
std::string dunacRevisar(const std::string& path);  // src/lsp.h
void setLanguage(const std::string& lang);         // src/idioma.h

static JavaVM* vm;
static jclass clase;  // org.duna.ejecutor.Programa
static jmethodID m_salida, m_ventana, m_fin;
static int entrada = -1;  // escribir aquí es escribir en la entrada estándar del programa

static JNIEnv* env() {
    JNIEnv* e = nullptr;
    if (vm->GetEnv((void**)&e, JNI_VERSION_1_6) == JNI_EDETACHED) vm->AttachCurrentThread(&e, nullptr);
    return e;
}

extern "C" JNIEXPORT jint JNI_OnLoad(JavaVM* v, void*) {
    vm = v;
    JNIEnv* e = env();
    jclass c = e->FindClass("org/duna/ejecutor/Programa");
    if (!c) return JNI_ERR;
    clase = (jclass)e->NewGlobalRef(c);
    m_salida = e->GetStaticMethodID(clase, "salida", "([B)V");
    m_ventana = e->GetStaticMethodID(clase, "ventana", "(Z)V");
    m_fin = e->GetStaticMethodID(clase, "fin", "(I)V");
    return JNI_VERSION_1_6;
}

// Lo que la consola de la actividad manda como entrada (una línea, con su \n).
extern "C" JNIEXPORT void JNICALL Java_org_duna_ejecutor_Programa_nativeEntrada(JNIEnv* e, jclass, jbyteArray b) {
    if (entrada < 0) return;
    jsize n = e->GetArrayLength(b);
    jbyte* p = e->GetByteArrayElements(b, nullptr);
    for (jsize hecho = 0; hecho < n;) {
        ssize_t k = write(entrada, p + hecho, (size_t)(n - hecho));
        if (k <= 0) break;
        hecho += (jsize)k;
    }
    e->ReleaseByteArrayElements(b, p, JNI_ABORT);
}

// El servicio Revisor (proceso ":revisor"): los errores y avisos de un programa, en
// JSON, sin compilarlo. Corre en un hilo con pila grande, como dunac.
struct Revision {
    std::string ruta, json;
};

static void* revisar_hilo(void* arg) {
    Revision* r = (Revision*)arg;
    r->json = dunacRevisar(r->ruta);
    return nullptr;
}

extern "C" JNIEXPORT jbyteArray JNICALL Java_org_duna_ejecutor_Revisor_revisar(JNIEnv* e, jclass, jstring ruta, jstring lib,
                                                                         jstring idioma) {
    auto texto = [&](jstring s) {
        const char* c = e->GetStringUTFChars(s, nullptr);
        std::string r = c;
        e->ReleaseStringUTFChars(s, c);
        return r;
    };
    setenv("DUNA_LIB", texto(lib).c_str(), 1);
    setLanguage(texto(idioma));
    Revision r{texto(ruta), "[]"};
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 256u << 20);
    pthread_t t;
    if (pthread_create(&t, &a, revisar_hilo, &r) == 0) pthread_join(t, nullptr);
    pthread_attr_destroy(&a);
    // En bytes UTF-8: NewStringUTF no acepta caracteres de 4 bytes (emoji).
    jbyteArray b = e->NewByteArray((jsize)r.json.size());
    e->SetByteArrayRegion(b, 0, (jsize)r.json.size(), (const jbyte*)r.json.data());
    return b;
}

// Lee la salida del programa (stdout y stderr juntos) y la pasa a la consola.
static void* lector(void* arg) {
    int fd = (int)(intptr_t)arg;
    JNIEnv* e = env();
    char buf[4096];
    for (;;) {
        ssize_t n = read(fd, buf, sizeof buf);
        if (n <= 0) break;
        __android_log_write(ANDROID_LOG_INFO, "duna", std::string(buf, (size_t)n).c_str());
        jbyteArray b = e->NewByteArray((jsize)n);
        e->SetByteArrayRegion(b, 0, (jsize)n, (const jbyte*)buf);
        e->CallStaticVoidMethod(clase, m_salida, b);
        e->DeleteLocalRef(b);
    }
    vm->DetachCurrentThread();
    return nullptr;
}

// Ganchos del runtime (débiles allí): la ventana se abrió o se cerró, y el programa
// terminó. fin no vuelve: el proceso queda esperando a que lo cierren.
extern "C" void duna_android_ventana(int abierta) { env()->CallStaticVoidMethod(clase, m_ventana, (jboolean)abierta); }

extern "C" [[noreturn]] void duna_android_fin(int codigo) {
    fflush(stdout);
    fflush(stderr);
    usleep(100 * 1000);  // que el lector alcance a pasar lo último
    env()->CallStaticVoidMethod(clase, m_fin, (jint)codigo);
    for (;;) pause();
}

// argv: app_process, el programa, la biblioteca estándar, el idioma, una carpeta
// temporal y si se optimiza ("2") o no ("0", arranca antes).
extern "C" JNIEXPORT int SDL_main(int argc, char** argv) {
    if (argc < 6) {
        fprintf(stderr, "ejecutor: faltan argumentos\n");
        duna_android_fin(2);
    }
    std::string programa = argv[1];
    setenv("DUNA_LIB", argv[2], 1);
    setenv("DUNA_LANG", argv[3], 1);
    setenv("TMPDIR", argv[4], 1);
    setenv("HOME", argv[4], 1);

    int sale[2], entra[2];
    if (pipe(sale) == 0) {
        dup2(sale[1], 1);
        dup2(sale[1], 2);
        close(sale[1]);
        pthread_t t;
        pthread_create(&t, nullptr, lector, (void*)(intptr_t)sale[0]);
        pthread_detach(t);
    }
    if (pipe(entra) == 0) {
        dup2(entra[0], 0);
        close(entra[0]);
        entrada = entra[1];
    }
    setvbuf(stdout, nullptr, _IOLBF, 0);
    setvbuf(stderr, nullptr, _IONBF, 0);

    // El programa corre en su carpeta, como con dunac jit en una terminal.
    size_t barra = programa.rfind('/');
    if (barra != std::string::npos) {
        chdir(programa.substr(0, barra).c_str());
        programa = programa.substr(barra + 1);
    }
    char a0[] = "dunac", a1[] = "jit", o0[] = "-O0";
    bool rapido = strcmp(argv[5], "0") == 0;
    char* args[] = {a0, a1, rapido ? o0 : programa.data(), rapido ? programa.data() : nullptr, nullptr};
    duna_android_fin(dunac_main(rapido ? 4 : 3, args));
}
