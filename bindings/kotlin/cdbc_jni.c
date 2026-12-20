/* libcdbc — Compiled DBC for CAN signal decoding.
 * Copyright (c) 2026 Race-AI. MIT License. See LICENSE file. */
/* JNI bridge for Kotlin/Java — full API coverage. */

#include <jni.h>
#include "cdbc/cdbc.h"
#include <string.h>
#include <stdlib.h>

/* ── Helpers ───────────────────────────────────────────────────────── */

static const char* jstr_get(JNIEnv *env, jstring s) {
    return s ? (*env)->GetStringUTFChars(env, s, NULL) : NULL;
}
static void jstr_release(JNIEnv *env, jstring s, const char *p) {
    if (s && p) (*env)->ReleaseStringUTFChars(env, s, p);
}
static jstring jstr_new(JNIEnv *env, const char *s) {
    return s ? (*env)->NewStringUTF(env, s) : NULL;
}

/* ── Init / Shutdown ──────────────────────────────────────────────── */

JNIEXPORT jint JNICALL
Java_com_raceai_cdbc_CDBC_init(JNIEnv *env, jclass cls, jstring sigPath) {
    const char *s = jstr_get(env, sigPath);
    jint r = s ? cdbc_init(s) : -1;
    jstr_release(env, sigPath, s);
    return r;
}

JNIEXPORT jint JNICALL
Java_com_raceai_cdbc_CDBC_initFromBuffer(JNIEnv *env, jclass cls, jstring sigText) {
    const char *s = jstr_get(env, sigText);
    jint r = s ? cdbc_init_from_buffer(s, strlen(s)) : -1;
    jstr_release(env, sigText, s);
    return r;
}

JNIEXPORT void JNICALL
Java_com_raceai_cdbc_CDBC_shutdown(JNIEnv *env, jclass cls) {
    cdbc_shutdown();
}

/* ── Lookups ───────────────────────────────────────────────────────── */

JNIEXPORT jstring JNICALL
Java_com_raceai_cdbc_CDBC_signalName(JNIEnv *env, jclass cls, jint id) {
    return jstr_new(env, cdbc_signal_name_ptr((uint16_t)id));
}

/* ── SHA-256 ───────────────────────────────────────────────────────── */

JNIEXPORT jbyteArray JNICALL
Java_com_raceai_cdbc_CDBC_sha256(JNIEnv *env, jclass cls, jbyteArray data) {
    if (!data) return NULL;
    jsize len = (*env)->GetArrayLength(env, data);
    jbyte *bytes = (*env)->GetByteArrayElements(env, data, NULL);
    uint8_t out[32];
    cdbc_sha256((const uint8_t *)bytes, (size_t)len, out);
    (*env)->ReleaseByteArrayElements(env, data, bytes, JNI_ABORT);
    jbyteArray result = (*env)->NewByteArray(env, 32);
    (*env)->SetByteArrayRegion(env, result, 0, 32, (const jbyte *)out);
    return result;
}

/* ── Mapping object ───────────────────────────────────────────────── */

JNIEXPORT jlong JNICALL
Java_com_raceai_cdbc_CDBCMapping_nativeLoad(JNIEnv *env, jclass cls, jstring path) {
    const char *p = jstr_get(env, path);
    cdbc_mapping_t *m = p ? cdbc_mapping_load(p) : NULL;
    jstr_release(env, path, p);
    return (jlong)(intptr_t)m;
}

JNIEXPORT jlong JNICALL
Java_com_raceai_cdbc_CDBCMapping_nativeLoadFromBuffer(JNIEnv *env, jclass cls, jstring text) {
    const char *t = jstr_get(env, text);
    cdbc_mapping_t *m = t ? cdbc_mapping_load_from_buffer(t, strlen(t)) : NULL;
    jstr_release(env, text, t);
    return (jlong)(intptr_t)m;
}

JNIEXPORT void JNICALL
Java_com_raceai_cdbc_CDBCMapping_nativeFree(JNIEnv *env, jclass cls, jlong ptr) {
    if (ptr) cdbc_mapping_free((cdbc_mapping_t *)(intptr_t)ptr);
}

JNIEXPORT jint JNICALL
Java_com_raceai_cdbc_CDBCMapping_nativeResolve(JNIEnv *env, jclass cls, jlong ptr, jstring vendor) {
    if (!ptr) return (jint)CDBC_SIG_NONE;
    const char *v = jstr_get(env, vendor);
    uint16_t r = v ? cdbc_mapping_resolve((const cdbc_mapping_t *)(intptr_t)ptr, v) : CDBC_SIG_NONE;
    jstr_release(env, vendor, v);
    return (jint)r;
}

/* ── Bit extraction ────────────────────────────────────────────────── */

JNIEXPORT jlong JNICALL
Java_com_raceai_cdbc_CDBC_extractIntel(JNIEnv *env, jclass cls,
                                        jbyteArray data, jint startBit, jint bitLength) {
    jsize len = (*env)->GetArrayLength(env, data);
    jbyte *bytes = (*env)->GetByteArrayElements(env, data, NULL);
    uint64_t r = cdbc_extract_intel((const uint8_t *)bytes, (size_t)len, startBit, bitLength);
    (*env)->ReleaseByteArrayElements(env, data, bytes, JNI_ABORT);
    return (jlong)r;
}

JNIEXPORT jlong JNICALL
Java_com_raceai_cdbc_CDBC_extractMotorola(JNIEnv *env, jclass cls,
                                           jbyteArray data, jint startBit, jint bitLength) {
    jsize len = (*env)->GetArrayLength(env, data);
    jbyte *bytes = (*env)->GetByteArrayElements(env, data, NULL);
    uint64_t r = cdbc_extract_motorola((const uint8_t *)bytes, (size_t)len, startBit, bitLength);
    (*env)->ReleaseByteArrayElements(env, data, bytes, JNI_ABORT);
    return (jlong)r;
}

JNIEXPORT jlong JNICALL
Java_com_raceai_cdbc_CDBC_extractSigned(JNIEnv *env, jclass cls,
                                         jbyteArray data, jint startBit, jint bitLength,
                                         jint byteOrder, jboolean isSigned) {
    jsize len = (*env)->GetArrayLength(env, data);
    jbyte *bytes = (*env)->GetByteArrayElements(env, data, NULL);
    int64_t r = cdbc_extract_signed((const uint8_t *)bytes, (size_t)len,
                                     startBit, bitLength, (uint8_t)byteOrder, isSigned);
    (*env)->ReleaseByteArrayElements(env, data, bytes, JNI_ABORT);
    return (jlong)r;
}

/* ── DBC Parser ────────────────────────────────────────────────────── */

JNIEXPORT jlong JNICALL
Java_com_raceai_cdbc_CDBCParser_nativeParseFile(JNIEnv *env, jclass cls,
                                                 jstring path, jstring name) {
    const char *p = jstr_get(env, path);
    const char *n = jstr_get(env, name);
    cdbc_dbc_database_t *db = cdbc_dbc_load(p, n);
    jstr_release(env, path, p);
    jstr_release(env, name, n);
    return (jlong)(intptr_t)db;
}

JNIEXPORT jlong JNICALL
Java_com_raceai_cdbc_CDBCParser_nativeParse(JNIEnv *env, jclass cls,
                                             jstring text, jstring name) {
    const char *t = jstr_get(env, text);
    const char *n = jstr_get(env, name);
    size_t len = t ? strlen(t) : 0;
    cdbc_dbc_database_t *db = t ? cdbc_dbc_create_from_buffer(t, len, n) : NULL;
    jstr_release(env, text, t);
    jstr_release(env, name, n);
    return (jlong)(intptr_t)db;
}

JNIEXPORT void JNICALL
Java_com_raceai_cdbc_CDBCParser_nativeFree(JNIEnv *env, jclass cls, jlong ptr) {
    if (ptr) cdbc_dbc_free((cdbc_dbc_database_t *)(intptr_t)ptr);
}

/* ── Schema ────────────────────────────────────────────────────────── */

JNIEXPORT jlong JNICALL
Java_com_raceai_cdbc_CDBCSchema_nativeRead(JNIEnv *env, jclass cls,
                                            jstring path, jboolean verify) {
    const char *p = jstr_get(env, path);
    cdbc_schema_t *s = p ? cdbc_schema_load(p, verify) : NULL;
    jstr_release(env, path, p);
    return (jlong)(intptr_t)s;
}

JNIEXPORT jlong JNICALL
Java_com_raceai_cdbc_CDBCSchema_nativeReadBuffer(JNIEnv *env, jclass cls,
                                                   jbyteArray data, jboolean verify) {
    if (!data) return 0;
    jsize len = (*env)->GetArrayLength(env, data);
    jbyte *bytes = (*env)->GetByteArrayElements(env, data, NULL);
    cdbc_schema_t *s = cdbc_schema_load_from_buffer((const uint8_t *)bytes, (size_t)len, verify);
    (*env)->ReleaseByteArrayElements(env, data, bytes, JNI_ABORT);
    return (jlong)(intptr_t)s;
}

JNIEXPORT jint JNICALL
Java_com_raceai_cdbc_CDBCSchema_nativeWrite(JNIEnv *env, jclass cls,
                                              jlong ptr, jstring path) {
    if (!ptr) return -1;
    const char *p = jstr_get(env, path);
    jint r = p ? cdbc_schema_save((const cdbc_schema_t *)(intptr_t)ptr, p) : -1;
    jstr_release(env, path, p);
    return r;
}

JNIEXPORT void JNICALL
Java_com_raceai_cdbc_CDBCSchema_nativeFree(JNIEnv *env, jclass cls, jlong ptr) {
    if (ptr) cdbc_schema_free((cdbc_schema_t *)(intptr_t)ptr);
}

JNIEXPORT void JNICALL
Java_com_raceai_cdbc_CDBCSchema_nativeEmbed(JNIEnv *env, jclass cls, jlong ptr,
                                             jstring dbcSource, jstring mapJson) {
    if (!ptr) return;
    const char *dbc = jstr_get(env, dbcSource);
    const char *mp = jstr_get(env, mapJson);
    cdbc_schema_embed((cdbc_schema_t *)(intptr_t)ptr,
        dbc, dbc ? strlen(dbc) : 0,
        mp, mp ? strlen(mp) : 0);
    jstr_release(env, dbcSource, dbc);
    jstr_release(env, mapJson, mp);
}

JNIEXPORT jstring JNICALL
Java_com_raceai_cdbc_CDBCSchema_nativeEmbeddedDbc(JNIEnv *env, jclass cls, jlong ptr) {
    if (!ptr) return NULL;
    const char *s = cdbc_schema_embedded_dbc_ptr((const cdbc_schema_t *)(intptr_t)ptr, NULL);
    return jstr_new(env, s);
}

JNIEXPORT jstring JNICALL
Java_com_raceai_cdbc_CDBCSchema_nativeEmbeddedMap(JNIEnv *env, jclass cls, jlong ptr) {
    if (!ptr) return NULL;
    const char *s = cdbc_schema_embedded_map_ptr((const cdbc_schema_t *)(intptr_t)ptr, NULL);
    return jstr_new(env, s);
}

/* ── Decoder ───────────────────────────────────────────────────────── */

JNIEXPORT jlong JNICALL
Java_com_raceai_cdbc_CDBCDecoder_nativeCreate(JNIEnv *env, jclass cls, jlong schemaPtr) {
    if (!schemaPtr) return 0;
    return (jlong)(intptr_t)cdbc_decoder_create((const cdbc_schema_t *)(intptr_t)schemaPtr);
}

JNIEXPORT void JNICALL
Java_com_raceai_cdbc_CDBCDecoder_nativeFree(JNIEnv *env, jclass cls, jlong ptr) {
    if (ptr) cdbc_decoder_free((cdbc_decoder_t *)(intptr_t)ptr);
}

JNIEXPORT void JNICALL
Java_com_raceai_cdbc_CDBCDecoder_nativeReset(JNIEnv *env, jclass cls, jlong ptr) {
    if (ptr) cdbc_decoder_reset((cdbc_decoder_t *)(intptr_t)ptr);
}

JNIEXPORT jobjectArray JNICALL
Java_com_raceai_cdbc_CDBCDecoder_nativeDecode(JNIEnv *env, jclass cls,
                                                jlong ptr, jint can_id, jbyteArray data) {
    if (!ptr || !data) return NULL;
    cdbc_decoder_t *dec = (cdbc_decoder_t *)(intptr_t)ptr;
    jsize data_len = (*env)->GetArrayLength(env, data);
    jbyte *bytes = (*env)->GetByteArrayElements(env, data, NULL);
    if (!bytes) return NULL;

    cdbc_decoded_t results[256];
    int n = cdbc_decode(dec, (uint32_t)can_id, (const uint8_t *)bytes, (size_t)data_len,
                        results, 256);
    (*env)->ReleaseByteArrayElements(env, data, bytes, JNI_ABORT);

    jclass objCls = (*env)->FindClass(env, "java/lang/Object");
    jclass arrCls = (*env)->FindClass(env, "[Ljava/lang/Object;");
    jobjectArray outer = (*env)->NewObjectArray(env, n, arrCls, NULL);
    if (!outer) return NULL;

    jclass intCls = (*env)->FindClass(env, "java/lang/Integer");
    jclass longCls = (*env)->FindClass(env, "java/lang/Long");
    jclass dblCls = (*env)->FindClass(env, "java/lang/Double");
    jmethodID intInit = (*env)->GetMethodID(env, intCls, "<init>", "(I)V");
    jmethodID longInit = (*env)->GetMethodID(env, longCls, "<init>", "(J)V");
    jmethodID dblInit = (*env)->GetMethodID(env, dblCls, "<init>", "(D)V");

    for (int i = 0; i < n; i++) {
        jobjectArray row = (*env)->NewObjectArray(env, 6, objCls, NULL);
        jobject v0 = (*env)->NewObject(env, intCls, intInit, (jint)results[i].seq);
        jobject v1 = (*env)->NewObject(env, intCls, intInit, (jint)results[i].signal_id);
        jobject v2 = (*env)->NewObject(env, longCls, longInit, (jlong)results[i].raw_value);
        jobject v3 = (*env)->NewObject(env, dblCls, dblInit, (jdouble)results[i].physical_value);
        jstring v4 = jstr_new(env, results[i].display_name);
        jstring v5 = jstr_new(env, results[i].label);

        (*env)->SetObjectArrayElement(env, row, 0, v0);
        (*env)->SetObjectArrayElement(env, row, 1, v1);
        (*env)->SetObjectArrayElement(env, row, 2, v2);
        (*env)->SetObjectArrayElement(env, row, 3, v3);
        (*env)->SetObjectArrayElement(env, row, 4, v4);
        (*env)->SetObjectArrayElement(env, row, 5, v5);
        (*env)->SetObjectArrayElement(env, outer, i, row);

        (*env)->DeleteLocalRef(env, v0);
        (*env)->DeleteLocalRef(env, v1);
        (*env)->DeleteLocalRef(env, v2);
        (*env)->DeleteLocalRef(env, v3);
        if (v4) (*env)->DeleteLocalRef(env, v4);
        if (v5) (*env)->DeleteLocalRef(env, v5);
        (*env)->DeleteLocalRef(env, row);
    }

    return outer;
}
