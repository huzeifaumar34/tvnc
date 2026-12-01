// Ponte JNI entre o app (Kotlin) e o núcleo RFB (C++).
#include <GLES2/gl2.h>
#include <jni.h>

#include <algorithm>
#include <memory>
#include <string>

#include "rfb/client.h"

namespace {

JavaVM* gVm = nullptr;
jmethodID mOnState, mOnFrame, mOnResize, mOnCursor, mOnClipboard, mOnBell;

struct Ctx {
  std::unique_ptr<rfb::Client> client;
  jobject listener = nullptr;  // referência global
  int texW = 0, texH = 0;      // tamanho da textura GL (usado só na thread GL)
};

JNIEnv* currentEnv() {
  JNIEnv* e = nullptr;
  if (gVm->GetEnv(reinterpret_cast<void**>(&e), JNI_VERSION_1_6) == JNI_EDETACHED) {
    gVm->AttachCurrentThread(&e, nullptr);
  }
  return e;
}

// UTF-8 (possivelmente inválido) -> String Java, sem nunca passar bytes inválidos ao JNI.
jstring toJString(JNIEnv* env, const std::string& s) {
  std::u16string out;
  size_t i = 0, n = s.size();
  while (i < n) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x80) {
      out.push_back(c >= 0x20 || c == '\n' ? c : u' ');
      i++;
    } else if ((c & 0xE0) == 0xC0 && i + 1 < n && (s[i + 1] & 0xC0) == 0x80) {
      out.push_back(static_cast<char16_t>(((c & 0x1F) << 6) | (s[i + 1] & 0x3F)));
      i += 2;
    } else if ((c & 0xF0) == 0xE0 && i + 2 < n && (s[i + 1] & 0xC0) == 0x80 && (s[i + 2] & 0xC0) == 0x80) {
      out.push_back(static_cast<char16_t>(((c & 0x0F) << 12) | ((s[i + 1] & 0x3F) << 6) | (s[i + 2] & 0x3F)));
      i += 3;
    } else {
      out.push_back(u'?');
      i++;
    }
  }
  return env->NewString(reinterpret_cast<const jchar*>(out.data()), static_cast<jsize>(out.size()));
}

// Texto da área de transferência do RFB é ISO 8859-1.
jstring latin1ToJString(JNIEnv* env, const std::string& s) {
  std::u16string out;
  out.reserve(s.size());
  for (unsigned char c : s) out.push_back(c);
  return env->NewString(reinterpret_cast<const jchar*>(out.data()), static_cast<jsize>(out.size()));
}

void clearPending(JNIEnv* env) {
  if (env->ExceptionCheck()) env->ExceptionClear();
}

Ctx* ctxOf(jlong h) { return reinterpret_cast<Ctx*>(h); }

}  // namespace

extern "C" {

JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void*) {
  gVm = vm;
  JNIEnv* env = nullptr;
  if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) return JNI_ERR;
  jclass cls = env->FindClass("dev/tvnc/rfb/RfbListener");
  if (!cls) return JNI_ERR;
  mOnState = env->GetMethodID(cls, "onState", "(IILjava/lang/String;)V");
  mOnFrame = env->GetMethodID(cls, "onFrameUpdated", "()V");
  mOnResize = env->GetMethodID(cls, "onResize", "(II)V");
  mOnCursor = env->GetMethodID(cls, "onCursor", "([BIIII)V");
  mOnClipboard = env->GetMethodID(cls, "onClipboard", "(Ljava/lang/String;)V");
  mOnBell = env->GetMethodID(cls, "onBell", "()V");
  if (!mOnState || !mOnFrame || !mOnResize || !mOnCursor || !mOnClipboard || !mOnBell) return JNI_ERR;
  return JNI_VERSION_1_6;
}

JNIEXPORT jlong JNICALL Java_dev_tvnc_rfb_RfbNative_create(JNIEnv* env, jobject, jobject listener) {
  Ctx* c = new Ctx();
  c->listener = env->NewGlobalRef(listener);

  rfb::Callbacks cb;
  cb.onState = [c](rfb::State s, rfb::ErrorCode e, const std::string& msg) {
    JNIEnv* env = currentEnv();
    jstring js = toJString(env, msg);
    env->CallVoidMethod(c->listener, mOnState, static_cast<jint>(s), static_cast<jint>(e), js);
    env->DeleteLocalRef(js);
    clearPending(env);
  };
  cb.onFrameUpdated = [c]() {
    JNIEnv* env = currentEnv();
    env->CallVoidMethod(c->listener, mOnFrame);
    clearPending(env);
  };
  cb.onResize = [c](int w, int h) {
    JNIEnv* env = currentEnv();
    env->CallVoidMethod(c->listener, mOnResize, w, h);
    clearPending(env);
  };
  cb.onCursor = [c](const rfb::CursorImage& img) {
    JNIEnv* env = currentEnv();
    jbyteArray arr = env->NewByteArray(static_cast<jsize>(img.rgba.size()));
    if (arr && !img.rgba.empty()) {
      env->SetByteArrayRegion(arr, 0, static_cast<jsize>(img.rgba.size()),
                              reinterpret_cast<const jbyte*>(img.rgba.data()));
    }
    env->CallVoidMethod(c->listener, mOnCursor, arr, img.width, img.height, img.hotX, img.hotY);
    if (arr) env->DeleteLocalRef(arr);
    clearPending(env);
  };
  cb.onClipboard = [c](const std::string& text) {
    JNIEnv* env = currentEnv();
    jstring js = latin1ToJString(env, text);
    env->CallVoidMethod(c->listener, mOnClipboard, js);
    env->DeleteLocalRef(js);
    clearPending(env);
  };
  cb.onBell = [c]() {
    JNIEnv* env = currentEnv();
    env->CallVoidMethod(c->listener, mOnBell);
    clearPending(env);
  };
  cb.onThreadExit = []() { gVm->DetachCurrentThread(); };

  c->client.reset(new rfb::Client(cb));
  return reinterpret_cast<jlong>(c);
}

JNIEXPORT void JNICALL Java_dev_tvnc_rfb_RfbNative_connect(JNIEnv* env, jobject, jlong h, jstring host, jint port,
                                                           jstring password) {
  Ctx* c = ctxOf(h);
  const char* hs = env->GetStringUTFChars(host, nullptr);
  const char* ps = env->GetStringUTFChars(password, nullptr);
  std::string hostStr(hs ? hs : ""), passStr(ps ? ps : "");
  if (hs) env->ReleaseStringUTFChars(host, hs);
  if (ps) env->ReleaseStringUTFChars(password, ps);
  c->client->start(hostStr, port, passStr);
}

JNIEXPORT void JNICALL Java_dev_tvnc_rfb_RfbNative_disconnect(JNIEnv*, jobject, jlong h) { ctxOf(h)->client->stop(); }

JNIEXPORT void JNICALL Java_dev_tvnc_rfb_RfbNative_destroy(JNIEnv* env, jobject, jlong h) {
  Ctx* c = ctxOf(h);
  c->client->stop();
  c->client.reset();
  env->DeleteGlobalRef(c->listener);
  delete c;
}

JNIEXPORT void JNICALL Java_dev_tvnc_rfb_RfbNative_sendPointer(JNIEnv*, jobject, jlong h, jint x, jint y, jint mask) {
  ctxOf(h)->client->sendPointer(x, y, mask);
}

JNIEXPORT void JNICALL Java_dev_tvnc_rfb_RfbNative_sendKey(JNIEnv*, jobject, jlong h, jint keysym, jboolean down) {
  ctxOf(h)->client->sendKey(static_cast<uint32_t>(keysym), down == JNI_TRUE);
}

// Chamada pela thread GL. Retorna: 0 = nada novo, 1 = atualizado, 2 = textura recriada,
// 3 = tela remota maior que o limite de textura da GPU.
JNIEXPORT jint JNICALL Java_dev_tvnc_rfb_RfbNative_uploadFrame(JNIEnv*, jobject, jlong h, jint tex) {
  Ctx* c = ctxOf(h);
  int result = 0;
  c->client->withFrame([&](const uint8_t* data, int w, int hh, const rfb::DirtyInfo& d) {
    GLint maxTex = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTex);
    if (w > maxTex || hh > maxTex) {
      result = 3;
      return;
    }
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(tex));
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    bool recreated = false;
    if (c->texW != w || c->texH != hh) {
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, hh, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
      c->texW = w;
      c->texH = hh;
      recreated = true;
    }
    if (recreated || d.full) {
      glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, hh, GL_RGBA, GL_UNSIGNED_BYTE, data);
      result = recreated ? 2 : 1;
    } else if (d.y1 > d.y0) {
      int y0 = std::max(0, d.y0), y1 = std::min(hh, d.y1);
      if (y1 > y0) {
        // faixa de linhas inteiras: memória contígua (ES 2.0 não tem GL_UNPACK_ROW_LENGTH)
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, y0, w, y1 - y0, GL_RGBA, GL_UNSIGNED_BYTE,
                        data + static_cast<size_t>(y0) * w * 4);
        result = 1;
      }
    }
  });
  return result;
}

// Contexto GL recriado: força reenvio completo.
JNIEXPORT void JNICALL Java_dev_tvnc_rfb_RfbNative_invalidateFrame(JNIEnv*, jobject, jlong h) {
  Ctx* c = ctxOf(h);
  c->texW = c->texH = 0;
  c->client->invalidateFrame();
}

}  // extern "C"
