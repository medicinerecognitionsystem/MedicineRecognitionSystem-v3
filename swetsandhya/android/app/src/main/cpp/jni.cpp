// The functions of data/NativeCore.kt, over the core's C interface. Text crosses
// as UTF-8 bytes, because JNI's own strings use another encoding.
#include <jni.h>
#include <medrec/c_api.h>

#include <cstring>

namespace {

medrec_core* core_of(jlong handle) { return reinterpret_cast<medrec_core*>(handle); }
medrec_scan* scan_of(jlong handle) { return reinterpret_cast<medrec_scan*>(handle); }
medrec_steps* steps_of(jlong handle) { return reinterpret_cast<medrec_steps*>(handle); }

// Frees the text. Null for null, and with an OutOfMemoryError waiting if there is no room.
jbyteArray taken(JNIEnv* env, char* text) {
  if (!text) return nullptr;
  auto size = static_cast<jsize>(std::strlen(text));
  jbyteArray bytes = env->NewByteArray(size);
  if (bytes) env->SetByteArrayRegion(bytes, 0, size, reinterpret_cast<const jbyte*>(text));
  medrec_free(text);
  return bytes;
}

// The bytes of a Java array for as long as this lives.
class Bytes {
 public:
  Bytes(JNIEnv* env, jbyteArray array)
      : env_(env), array_(array), data_(array ? env->GetByteArrayElements(array, nullptr) : nullptr) {}
  ~Bytes() {
    if (data_) env_->ReleaseByteArrayElements(array_, data_, JNI_ABORT);
  }
  Bytes(const Bytes&) = delete;
  Bytes& operator=(const Bytes&) = delete;

  const void* data() const { return data_; }
  size_t size() const { return data_ ? static_cast<size_t>(env_->GetArrayLength(array_)) : 0; }

 private:
  JNIEnv* env_;
  jbyteArray array_;
  jbyte* data_;
};

}  // namespace

#define NATIVE(result, name) \
  extern "C" JNIEXPORT result JNICALL Java_np_edu_mrs_swetsandhya_data_Native_##name

// files: direct buffers, in the order of medrec_files, and last the model for the smaller lines.
NATIVE(jlong, open)(JNIEnv* env, jobject, jobjectArray files) {
  medrec_bytes parts[7] = {};
  for (jsize i = 0; i < 7; ++i) {
    jobject buffer = env->GetObjectArrayElement(files, i);
    parts[i] = {env->GetDirectBufferAddress(buffer), static_cast<size_t>(env->GetDirectBufferCapacity(buffer))};
    env->DeleteLocalRef(buffer);
  }
  medrec_files given = {parts[0], parts[1], parts[2], parts[3], parts[4], parts[5]};
  char* error = nullptr;
  medrec_core* core = medrec_core_create_mixed(&given, &parts[6], 0, &error);
  if (!core) {
    env->ThrowNew(env->FindClass("java/lang/IllegalStateException"), error ? error : "no core");
  }
  medrec_free(error);
  return reinterpret_cast<jlong>(core);
}

NATIVE(void, close)(JNIEnv*, jobject, jlong core) { medrec_core_close(core_of(core)); }

NATIVE(jlong, scan)(JNIEnv* env, jobject, jlong core, jbyteArray photo) {
  Bytes bytes(env, photo);
  return reinterpret_cast<jlong>(medrec_scan_encoded(core_of(core), bytes.data(), bytes.size()));
}

NATIVE(jlong, openSteps)(JNIEnv* env, jobject, jlong core, jbyteArray photo) {
  Bytes bytes(env, photo);
  return reinterpret_cast<jlong>(
      medrec_steps_encoded(core_of(core), bytes.data(), bytes.size(), MEDREC_FIRST_LINES));
}

// pixels: one int each, as Android's Color has them, which in memory is blue, green, red, alpha.
NATIVE(jlong, openPixelSteps)(JNIEnv* env, jobject, jlong core, jintArray pixels, jint width, jint height) {
  if (env->GetArrayLength(pixels) < static_cast<jlong>(width) * height) return 0;
  jint* values = env->GetIntArrayElements(pixels, nullptr);
  if (!values) return 0;
  medrec_steps* steps = medrec_steps_pixels(core_of(core), values, width, height, static_cast<size_t>(width) * 4,
                                            MEDREC_BGRA, MEDREC_FIRST_LINES);
  env->ReleaseIntArrayElements(pixels, values, JNI_ABORT);
  return reinterpret_cast<jlong>(steps);
}

NATIVE(jlong, firstStep)(JNIEnv*, jobject, jlong steps) {
  return reinterpret_cast<jlong>(medrec_steps_first(steps_of(steps)));
}

NATIVE(jboolean, hasMoreSteps)(JNIEnv*, jobject, jlong steps) { return medrec_steps_more(steps_of(steps)) == 1; }

NATIVE(jlong, fullStep)(JNIEnv*, jobject, jlong steps) {
  return reinterpret_cast<jlong>(medrec_steps_full(steps_of(steps)));
}

NATIVE(void, stopSteps)(JNIEnv*, jobject, jlong steps) { medrec_steps_stop(steps_of(steps)); }

NATIVE(void, freeSteps)(JNIEnv*, jobject, jlong steps) { medrec_steps_free(steps_of(steps)); }

NATIVE(jbyteArray, scanJson)(JNIEnv* env, jobject, jlong scan) {
  return taken(env, medrec_scan_json(scan_of(scan)));
}

NATIVE(void, freeScan)(JNIEnv*, jobject, jlong scan) { medrec_scan_free(scan_of(scan)); }
