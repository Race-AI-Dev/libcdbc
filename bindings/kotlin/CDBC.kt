/* libcdbc — Compiled DBC for CAN signal decoding.
 * Copyright (c) 2026 Race-AI. MIT License. See LICENSE file. */

package com.raceai.cdbc

data class DecodedSignal(
    val seq: Int,
    val signalId: Int,
    val rawValue: Long,
    val physicalValue: Double,
    val displayName: String?,
    val label: String?,
) {
    /** Exact bit pattern for unsigned 64-bit fields. */
    val rawBits: ULong get() = rawValue.toULong()
}

/** Static JNI bridge to libcdbc — full API. */
object CDBC {
    init { System.loadLibrary("cdbc_jni") }

    const val SIG_NONE = 0xFFFF

    // Init / shutdown
    @JvmStatic external fun init(signalsPath: String): Int
    @JvmStatic external fun initFromBuffer(sigText: String): Int
    @JvmStatic external fun shutdown()

    // Lookups
    @JvmStatic external fun signalName(id: Int): String?

    // SHA-256
    @JvmStatic external fun sha256(data: ByteArray): ByteArray

    // Bit extraction
    @JvmStatic external fun extractIntel(data: ByteArray, startBit: Int, bitLength: Int): Long
    @JvmStatic external fun extractMotorola(data: ByteArray, startBit: Int, bitLength: Int): Long
    @JvmStatic external fun extractSigned(data: ByteArray, startBit: Int, bitLength: Int,
                                           byteOrder: Int, isSigned: Boolean): Long
}

/** Parsed .dbc file handle. */
class CDBCParser private constructor(private var ptr: Long) : AutoCloseable {
    companion object {
        @JvmStatic private external fun nativeParseFile(path: String, name: String): Long
        @JvmStatic private external fun nativeParse(text: String, name: String): Long
        @JvmStatic private external fun nativeFree(ptr: Long)

        fun parseFile(path: String, name: String = "Untitled"): CDBCParser {
            val ptr = nativeParseFile(path, name)
            if (ptr == 0L) throw IllegalArgumentException("Failed to parse DBC: $path")
            return CDBCParser(ptr)
        }

        fun parse(text: String, name: String = "Untitled"): CDBCParser {
            val ptr = nativeParse(text, name)
            if (ptr == 0L) throw IllegalArgumentException("Failed to parse DBC")
            return CDBCParser(ptr)
        }
    }

    internal fun nativePtr(): Long = ptr

    override fun close() {
        val p = ptr; if (p != 0L) { ptr = 0L; nativeFree(p) }
    }
}

/** Per-car signal mapping. Requires CDBC.init() first. */
class CDBCMapping private constructor(private var ptr: Long) : AutoCloseable {
    companion object {
        @JvmStatic private external fun nativeLoad(path: String): Long
        @JvmStatic private external fun nativeLoadFromBuffer(text: String): Long
        @JvmStatic private external fun nativeFree(ptr: Long)
        @JvmStatic private external fun nativeResolve(ptr: Long, vendorName: String): Int

        fun load(path: String): CDBCMapping {
            val ptr = nativeLoad(path)
            if (ptr == 0L) throw IllegalArgumentException("Failed to load mapping: $path")
            return CDBCMapping(ptr)
        }

        fun loadFromBuffer(text: String): CDBCMapping {
            val ptr = nativeLoadFromBuffer(text)
            if (ptr == 0L) throw IllegalArgumentException("Failed to load mapping from buffer")
            return CDBCMapping(ptr)
        }
    }

    internal fun nativePtr(): Long = ptr

    fun resolve(vendorName: String): Int {
        val p = ptr; if (p == 0L) return CDBC.SIG_NONE
        return nativeResolve(p, vendorName)
    }

    override fun close() {
        val p = ptr; if (p != 0L) { ptr = 0L; nativeFree(p) }
    }
}

/** Compiled .cdbc schema handle. */
class CDBCSchema private constructor(private var ptr: Long) : AutoCloseable {
    companion object {
        @JvmStatic private external fun nativeRead(path: String, verifyHash: Boolean): Long
        @JvmStatic private external fun nativeReadBuffer(data: ByteArray, verifyHash: Boolean): Long
        @JvmStatic private external fun nativeWrite(ptr: Long, path: String): Int
        @JvmStatic private external fun nativeFree(ptr: Long)
        @JvmStatic private external fun nativeEmbeddedDbc(ptr: Long): String?
        @JvmStatic private external fun nativeEmbeddedMap(ptr: Long): String?
        @JvmStatic private external fun nativeEmbed(ptr: Long, dbcSource: String?, mapJson: String?)

        fun read(path: String, verifyHash: Boolean = true): CDBCSchema {
            val ptr = nativeRead(path, verifyHash)
            if (ptr == 0L) throw IllegalArgumentException("Failed to read schema: $path")
            return CDBCSchema(ptr)
        }

        fun readBuffer(data: ByteArray, verifyHash: Boolean = true): CDBCSchema {
            val ptr = nativeReadBuffer(data, verifyHash)
            if (ptr == 0L) throw IllegalArgumentException("Failed to read schema from buffer")
            return CDBCSchema(ptr)
        }
    }

    internal fun nativePtr(): Long = ptr

    fun write(path: String): Int {
        val p = ptr; if (p == 0L) return -1
        return nativeWrite(p, path)
    }

    /** Embed or replace the DBC source and mapping JSON. Pass null to clear. */
    fun embed(dbcSource: String? = null, mapJson: String? = null) {
        val p = ptr; if (p != 0L) nativeEmbed(p, dbcSource, mapJson)
    }

    /** Original DBC source text, if embedded with --embed-source. */
    val embeddedDbcSource: String? get() = if (ptr != 0L) nativeEmbeddedDbc(ptr) else null

    /** Mapping JSON, if embedded with --embed-source. */
    val embeddedMapJson: String? get() = if (ptr != 0L) nativeEmbeddedMap(ptr) else null

    override fun close() {
        val p = ptr; if (p != 0L) { ptr = 0L; nativeFree(p) }
    }
}

/** CAN frame decoder. */
class CDBCDecoder private constructor(
    private val schema: CDBCSchema,
    private var ptr: Long
) : AutoCloseable {
    companion object {
        @JvmStatic private external fun nativeCreate(schemaPtr: Long): Long
        @JvmStatic private external fun nativeFree(ptr: Long)
        @JvmStatic private external fun nativeReset(ptr: Long)
        @JvmStatic private external fun nativeDecode(ptr: Long, canId: Int, data: ByteArray): Array<Array<Any?>>?

        fun create(schema: CDBCSchema): CDBCDecoder {
            val ptr = nativeCreate(schema.nativePtr())
            if (ptr == 0L) throw IllegalStateException("Failed to create decoder")
            return CDBCDecoder(schema, ptr)
        }
    }

    fun decode(canId: Int, data: ByteArray): List<DecodedSignal> {
        val p = ptr; if (p == 0L) return emptyList()
        val raw = nativeDecode(p, canId, data) ?: return emptyList()
        return raw.map { row ->
            DecodedSignal(
                seq = row[0] as Int,
                signalId = row[1] as Int,
                rawValue = row[2] as Long,
                physicalValue = row[3] as Double,
                displayName = row[4] as? String,
                label = row[5] as? String,
            )
        }
    }

    fun reset() { if (ptr != 0L) nativeReset(ptr) }

    override fun close() {
        val p = ptr; if (p != 0L) { ptr = 0L; nativeFree(p) }
    }
}
