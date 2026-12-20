/* libcdbc — Compiled DBC for CAN signal decoding.
 * Copyright (c) 2026 Race-AI. MIT License. See LICENSE file. */
/* Full Swift binding — mirrors the old Race-AICDBCKit API surface. */

import Clibcdbc
import Foundation

// MARK: - Constants

public let CDBC_SIGNAL_NONE: UInt16 = 0xFFFF

// MARK: - Errors

public enum CDBCError: Error, LocalizedError {
    case loadFailed(String, String)
    case readFailed(String)
    case readBufferFailed
    case writeFailed(String)
    case compileFailed
    case decoderFailed
    case parseFailed(String)

    public var errorDescription: String? {
        switch self {
        case .loadFailed(let what, let path): return "Failed to load \(what) from \(path)"
        case .readFailed(let path):           return "Failed to read schema: \(path)"
        case .readBufferFailed:               return "Failed to read schema from buffer"
        case .writeFailed(let path):          return "Failed to write schema: \(path)"
        case .compileFailed:                  return "Schema compilation failed"
        case .decoderFailed:                  return "Failed to create decoder"
        case .parseFailed(let name):          return "Failed to parse DBC: \(name)"
        }
    }
}

// MARK: - Data Loading

public enum CDBCData {
    /// Initialize libcdbc with signal registry. Call once at startup.
    public static func initialize(signals: String) throws {
        let rc = cdbc_init(signals)
        guard rc == 0 else { throw CDBCError.loadFailed("init", signals) }
    }

    /// Initialize from in-memory string.
    public static func initialize(signalsJSON: String) throws {
        let rc = signalsJSON.withCString { sig in
            cdbc_init_from_buffer(sig, signalsJSON.utf8.count)
        }
        guard rc == 0 else { throw CDBCError.loadFailed("init", "(buffer)") }
    }

    /// Tear down global state.
    public static func shutdown() { cdbc_shutdown() }

    public static func signalName(for id: UInt16) -> String? {
        guard let p = cdbc_signal_name_ptr(id) else { return nil }
        return String(cString: p)
    }
}

// MARK: - Mapping

/// Per-car signal mapping. Load from .map file or JSON buffer.
/// Requires `CDBCData.initialize()` first.
public final class CDBCMapping {
    private let ptr: OpaquePointer

    public init(path: String) throws {
        guard let p = cdbc_mapping_load(path) else {
            throw CDBCError.loadFailed("mapping", path)
        }
        self.ptr = p
    }

    public init(json: String) throws {
        guard let p = json.withCString({ cdbc_mapping_load_from_buffer($0, json.utf8.count) }) else {
            throw CDBCError.loadFailed("mapping", "(buffer)")
        }
        self.ptr = p
    }

    deinit { cdbc_mapping_free(ptr) }

    public func resolve(_ vendorName: String) -> UInt16 {
        cdbc_mapping_resolve(ptr, vendorName)
    }

    internal var _ptr: OpaquePointer { ptr }
}

// MARK: - Value Types

public struct BitField: Sendable, Equatable {
    public let startBit: UInt16
    public let bitLength: UInt16
    public let byteOrder: UInt8

    public init(startBit: UInt16, bitLength: UInt16, byteOrder: UInt8) {
        self.startBit = startBit
        self.bitLength = bitLength
        self.byteOrder = byteOrder
    }

    init(_ c: cdbc_bitfield_t) {
        startBit = c.start_bit
        bitLength = c.bit_length
        byteOrder = c.byte_order
    }
}

public struct CompositeOp: Sendable, Equatable {
    public let signBit: BitField
    public let negateWhen: Int

    init(_ c: cdbc_composite_t) {
        signBit = BitField(c.sign_bit)
        negateWhen = Int(c.negate_when)
    }
}

public struct CompiledSignal: Sendable, Identifiable {
    public let seq: UInt32
    public let signalID: UInt16
    public let displayName: String
    public let originalName: String
    public let startBit: UInt16
    public let bitLength: UInt16
    public let byteOrder: UInt8
    public let isSigned: Bool
    public let factor: Double
    public let offset: Double
    public let unit: String
    public let composite: CompositeOp?
    public let valueTable: [Int: String]?

    public var id: UInt32 { seq }

    init(_ c: cdbc_signal_t) {
        seq = c.seq
        signalID = c.signal_id
        displayName = c.display_name.map { String(cString: $0) } ?? ""
        originalName = c.original_name.map { String(cString: $0) } ?? ""
        startBit = c.start_bit
        bitLength = c.bit_length
        byteOrder = c.byte_order
        isSigned = c.is_signed
        factor = c.factor
        offset = c.offset
        unit = c.unit.map { String(cString: $0) } ?? ""
        composite = c.composite.present ? CompositeOp(c.composite) : nil
        if c.value_table_count > 0, let vt = c.value_table {
            var table = [Int: String]()
            for i in 0..<Int(c.value_table_count) {
                let label = vt[i].label.map { String(cString: $0) } ?? ""
                table[Int(vt[i].raw_value)] = label
            }
            valueTable = table
        } else {
            valueTable = nil
        }
    }
}

public struct MuxVariant: Sendable {
    public let muxValue: Int16
    public let signals: [CompiledSignal]

    init(_ c: cdbc_mux_variant_t) {
        muxValue = c.mux_value
        var sigs = [CompiledSignal]()
        if let s = c.signals {
            for i in 0..<Int(c.signal_count) { sigs.append(CompiledSignal(s[i])) }
        }
        signals = sigs
    }
}

public struct MuxDispatch: Sendable {
    public let selector: BitField
    public let variants: [MuxVariant]

    init(_ c: cdbc_mux_dispatch_t) {
        selector = BitField(c.selector)
        var vs = [MuxVariant]()
        if let v = c.variants {
            for i in 0..<Int(c.variant_count) { vs.append(MuxVariant(v[i])) }
        }
        variants = vs
    }
}

public struct CompiledMessage: Sendable, Identifiable {
    public let messageID: UInt32
    public let name: String
    public let dlc: UInt8
    public let declaredRateHz: Float?
    public let signals: [CompiledSignal]
    public let muxDispatch: MuxDispatch?

    public var id: UInt32 { messageID }

    init(_ c: cdbc_message_t) {
        messageID = c.message_id
        name = c.name.map { String(cString: $0) } ?? ""
        dlc = c.dlc
        declaredRateHz = c.declared_rate_hz > 0 ? c.declared_rate_hz : nil
        var sigs = [CompiledSignal]()
        if let s = c.signals {
            for i in 0..<Int(c.signal_count) { sigs.append(CompiledSignal(s[i])) }
        }
        signals = sigs
        muxDispatch = c.mux_dispatch.map { MuxDispatch($0.pointee) }
    }
}

public struct DecodedSignal: Sendable {
    public let seq: UInt32
    public let signalID: UInt16
    public let displayName: String
    public let rawValue: Int64
    /// Exact bit pattern for unsigned 64-bit fields, even when Double loses precision.
    public var rawBits: UInt64 { UInt64(bitPattern: rawValue) }
    public let physicalValue: Double
    public let label: String?
}

// MARK: - Schema

public final class CDBCSchema {
    public let schemaID: String
    public let schemaVersion: UInt16
    public let sourceDBCName: String
    public let sourceDBCHash: String
    public let compiledAt: Date
    public let make: String
    public let model: String
    public let yearHint: String
    public let messages: [UInt32: CompiledMessage]
    public let contentHash: String

    public var isFinalized: Bool { !contentHash.isEmpty }

    /// Embedded DBC source text, if the .cdbc was compiled with --embed-source.
    public var embeddedDBCSource: String? {
        guard let p = _cPtr.pointee.embedded.dbc_source else { return nil }
        return String(cString: p)
    }

    /// Embedded mapping JSON, if the .cdbc was compiled with --embed-source.
    public var embeddedMapJSON: String? {
        guard let p = _cPtr.pointee.embedded.map_json else { return nil }
        return String(cString: p)
    }

    /// Embed or replace the DBC source and mapping JSON. Pass nil to clear.
    public func embed(dbcSource: String?, mapJSON: String?) {
        dbcSource.withOptionalUTF8 { dbcPtr, dbcLen in
            mapJSON.withOptionalUTF8 { mapPtr, mapLen in
                cdbc_schema_embed(_cPtr, dbcPtr, dbcLen, mapPtr, mapLen)
            }
        }
    }

    public var availableSignalIDs: Set<UInt16> {
        var result = Set<UInt16>()
        for msg in messages.values {
            for sig in msg.signals where sig.signalID != CDBC_SIGNAL_NONE {
                result.insert(sig.signalID)
            }
            if let mux = msg.muxDispatch {
                for v in mux.variants {
                    for sig in v.signals where sig.signalID != CDBC_SIGNAL_NONE {
                        result.insert(sig.signalID)
                    }
                }
            }
        }
        return result
    }

    public var allSignals: [CompiledSignal] {
        var result = [CompiledSignal]()
        for id in messages.keys.sorted() {
            let msg = messages[id]!
            result.append(contentsOf: msg.signals)
            if let mux = msg.muxDispatch {
                for v in mux.variants { result.append(contentsOf: v.signals) }
            }
        }
        return result
    }

    /// Pointer to the C schema for use with decoder. Caller must not free.
    let _cPtr: UnsafeMutablePointer<cdbc_schema_t>

    init(schemaID: String, schemaVersion: UInt16, sourceDBCName: String,
         sourceDBCHash: String, compiledAt: Date, make: String, model: String,
         yearHint: String, messages: [UInt32: CompiledMessage],
         contentHash: String, _cPtr: UnsafeMutablePointer<cdbc_schema_t>) {
        self.schemaID = schemaID; self.schemaVersion = schemaVersion
        self.sourceDBCName = sourceDBCName; self.sourceDBCHash = sourceDBCHash
        self.compiledAt = compiledAt; self.make = make; self.model = model
        self.yearHint = yearHint
        self.messages = messages; self.contentHash = contentHash
        self._cPtr = _cPtr
    }

    deinit {
        cdbc_schema_free(_cPtr)
    }
}

// MARK: - Schema Reader

public enum CDBCSchemaReader {
    public static func read(from url: URL, verifyHash: Bool = true) -> CDBCSchema? {
        read(from: url.path, verifyHash: verifyHash)
    }

    public static func read(from path: String, verifyHash: Bool = true) -> CDBCSchema? {
        guard let ptr = cdbc_schema_load(path, verifyHash) else { return nil }
        return schemaFromC(ptr)
    }

    public static func read(from data: Data, verifyHash: Bool = true) -> CDBCSchema? {
        data.withUnsafeBytes { buf in
            guard let base = buf.baseAddress?.assumingMemoryBound(to: UInt8.self) else { return nil }
            guard let ptr = cdbc_schema_load_from_buffer(base, data.count, verifyHash) else { return nil }
            return schemaFromC(ptr)
        }
    }
}

// MARK: - Schema Writer

public enum CDBCSchemaWriter {
    @discardableResult
    public static func write(_ schema: CDBCSchema, to url: URL) throws -> CDBCSchema {
        let rc = cdbc_schema_save(schema._cPtr, url.path)
        guard rc == 0 else { throw CDBCError.writeFailed(url.path) }
        // Re-read to get the finalized content hash
        guard let finalized = CDBCSchemaReader.read(from: url, verifyHash: false) else {
            throw CDBCError.readFailed(url.path)
        }
        return finalized
    }

}

// MARK: - Decoder

public final class CDBCDecoder {
    public let schema: CDBCSchema
    private let ptr: OpaquePointer

    public private(set) var currentState: [UInt32: DecodedSignal] = [:]

    public init(schema: CDBCSchema) throws {
        self.schema = schema
        guard let p = cdbc_decoder_create(schema._cPtr) else {
            throw CDBCError.decoderFailed
        }
        self.ptr = p
    }

    deinit { cdbc_decoder_free(ptr) }

    @discardableResult
    public func decode(id: UInt32, data: [UInt8]) -> [DecodedSignal] {
        var buf = data
        while buf.count < 8 { buf.append(0) }
        var results = [cdbc_decoded_t](repeating: cdbc_decoded_t(), count: 256)
        let n = cdbc_decode(ptr, id, buf, buf.count, &results, 256)
        var decoded = [DecodedSignal]()
        for i in 0..<Int(n) {
            let d = results[i]
            let sig = DecodedSignal(
                seq: d.seq,
                signalID: d.signal_id,
                displayName: d.display_name.map { String(cString: $0) } ?? "",
                rawValue: d.raw_value,
                physicalValue: d.physical_value,
                label: d.label.map { String(cString: $0) }
            )
            decoded.append(sig)
            currentState[sig.seq] = sig
        }
        return decoded
    }

    public var currentSignalsByName: [String: Double] {
        Dictionary(currentState.values.map { ($0.displayName, $0.physicalValue) },
                   uniquingKeysWith: { _, new in new })
    }

    public func reset() {
        currentState.removeAll()
        cdbc_decoder_reset(ptr)
    }
}

// MARK: - DBC Parser

public struct DBCSignal: Sendable {
    public let name: String
    public let startBit: Int
    public let bitLength: Int
    public let byteOrder: Int
    public let isSigned: Bool
    public let factor: Double
    public let offset: Double
    public let minimum: Double
    public let maximum: Double
    public let unit: String
    public let multiplexType: MultiplexType
    public let valueDescriptions: [Int: String]?

    public enum MultiplexType: Sendable, Equatable {
        case none
        case multiplexor
        case multiplexed(Int)
    }
}

public struct DBCMessage: Sendable {
    public let id: UInt32
    public let name: String
    public let dlc: UInt8
    public let signals: [String: DBCSignal]
}

public struct DBCDatabase: Sendable {
    public let name: String
    public let messages: [UInt32: DBCMessage]

    public var allSignalNames: [String] {
        messages.values.flatMap { $0.signals.keys }.sorted()
    }
}

public enum DBCParser {
    public static func parse(data: Data, name: String = "Untitled") -> DBCDatabase? {
        guard let text = String(data: data, encoding: .utf8)
                ?? String(data: data, encoding: .isoLatin1) else { return nil }
        return parse(text: text, name: name)
    }

    public static func parse(text: String, name: String = "Untitled") -> DBCDatabase? {
        guard let ptr = text.withCString({ cdbc_dbc_create_from_buffer($0, text.utf8.count, name) }) else {
            return nil
        }
        defer { cdbc_dbc_free(ptr) }
        return dbcFromC(ptr.pointee, name: name)
    }
}

// MARK: - Compiler Input Types

public struct RawSignalDef: Sendable {
    public let name: String
    public let messageID: UInt32
    public let startBit: Int
    public let bitLength: Int
    public let byteOrder: Int
    public let isSigned: Bool
    public let factor: Double
    public let offset: Double
    public let unit: String
    public let mux: MuxInfo
    public let valueTable: [Int: String]?

    public init(name: String, messageID: UInt32, startBit: Int, bitLength: Int,
                byteOrder: Int, isSigned: Bool, factor: Double, offset: Double,
                unit: String, mux: MuxInfo, valueTable: [Int: String]?) {
        self.name = name; self.messageID = messageID; self.startBit = startBit
        self.bitLength = bitLength; self.byteOrder = byteOrder; self.isSigned = isSigned
        self.factor = factor; self.offset = offset; self.unit = unit
        self.mux = mux; self.valueTable = valueTable
    }
}

public enum MuxInfo: Sendable, Equatable {
    case none, multiplexor, multiplexed(Int)
}

public struct RawMessageDef: Sendable {
    public let id: UInt32
    public let name: String
    public let dlc: UInt8
    public let declaredRateHz: Float?
    public let signals: [RawSignalDef]

    public init(id: UInt32, name: String, dlc: UInt8, declaredRateHz: Float?, signals: [RawSignalDef]) {
        self.id = id; self.name = name; self.dlc = dlc
        self.declaredRateHz = declaredRateHz; self.signals = signals
    }
}

// MARK: - Compiler

public enum CDBCSchemaCompiler {
    public struct SignalMapping: Sendable {
        public let originalName: String
        public let messageID: UInt32?
        public let signalID: UInt16

        public init(originalName: String, messageID: UInt32? = nil, signalID: UInt16) {
            self.originalName = originalName
            self.messageID = messageID
            self.signalID = signalID
        }
    }

    public struct CompositeHint: Sendable {
        public let magnitudeName: String
        public let signName: String
        public let signalID: UInt16
        public let negateWhen: Int

        public init(magnitudeName: String, signName: String, signalID: UInt16, negateWhen: Int) {
            self.magnitudeName = magnitudeName; self.signName = signName
            self.signalID = signalID; self.negateWhen = negateWhen
        }
    }

    public struct SchemaMetadata: Sendable {
        public let schemaID: String
        public let schemaVersion: UInt16
        public let sourceDBCName: String
        public let sourceDBCHash: String
        public let make: String
        public let model: String
        public let yearHint: String

        public init(schemaID: String, schemaVersion: UInt16, sourceDBCName: String,
                    sourceDBCHash: String, make: String, model: String,
                    yearHint: String) {
            self.schemaID = schemaID; self.schemaVersion = schemaVersion
            self.sourceDBCName = sourceDBCName; self.sourceDBCHash = sourceDBCHash
            self.make = make; self.model = model; self.yearHint = yearHint
        }
    }

    public static func compile(
        messages: [RawMessageDef],
        mappings: [SignalMapping],
        composites: [CompositeHint],
        metadata: SchemaMetadata
    ) throws -> CDBCSchema {
        // Convert Swift messages to C
        var cMessages = messages.map { msg -> cdbc_raw_message_t in
            var cm = cdbc_raw_message_t()
            cm.id = msg.id
            cm.name = strdup(msg.name)
            cm.dlc = msg.dlc
            cm.declared_rate_hz = msg.declaredRateHz ?? 0
            cm.signal_count = UInt16(msg.signals.count)
            if !msg.signals.isEmpty {
                let sigs = UnsafeMutablePointer<cdbc_raw_signal_t>.allocate(capacity: msg.signals.count)
                for (i, sig) in msg.signals.enumerated() {
                    sigs[i] = cdbc_raw_signal_t()
                    sigs[i].name = strdup(sig.name)
                    sigs[i].message_id = sig.messageID
                    sigs[i].start_bit = Int32(sig.startBit)
                    sigs[i].bit_length = Int32(sig.bitLength)
                    sigs[i].byte_order = Int32(sig.byteOrder)
                    sigs[i].is_signed = sig.isSigned
                    sigs[i].factor = sig.factor
                    sigs[i].offset = sig.offset
                    sigs[i].unit = strdup(sig.unit)
                    switch sig.mux {
                    case .none:          sigs[i].mux_type = CDBC_MUX_NONE
                    case .multiplexor:   sigs[i].mux_type = CDBC_MUX_MULTIPLEXOR
                    case .multiplexed(let v):
                        sigs[i].mux_type = CDBC_MUX_MULTIPLEXED
                        sigs[i].mux_value = Int32(v)
                    }
                    // value table not marshaled for now
                }
                cm.signals = sigs
            }
            return cm
        }

        // Convert mappings
        var cMappings = mappings.map { m -> cdbc_signal_mapping_t in
            var cm = cdbc_signal_mapping_t()
            cm.original_name = strdup(m.originalName)
            cm.message_id = m.messageID ?? 0xFFFFFFFF
            cm.signal_id = m.signalID
            return cm
        }

        // Convert composites
        var cComposites = composites.map { c -> cdbc_composite_hint_t in
            var ch = cdbc_composite_hint_t()
            ch.magnitude_name = strdup(c.magnitudeName)
            ch.sign_name = strdup(c.signName)
            ch.signal_id = c.signalID
            ch.negate_when = Int32(c.negateWhen)
            return ch
        }

        // Convert metadata
        var cMeta = cdbc_metadata_t()
        cMeta.schema_id = strdup(metadata.schemaID)
        cMeta.schema_version = metadata.schemaVersion
        cMeta.source_dbc_name = strdup(metadata.sourceDBCName)
        cMeta.source_dbc_hash = strdup(metadata.sourceDBCHash)
        cMeta.make = strdup(metadata.make)
        cMeta.model = strdup(metadata.model)
        cMeta.year_hint = strdup(metadata.yearHint)

        let result = cdbc_compile(
            &cMessages, UInt16(cMessages.count),
            &cMappings, UInt16(cMappings.count),
            &cComposites, UInt16(cComposites.count),
            &cMeta
        )

        // Free C temporaries
        for cm in cMessages {
            free(cm.name)
            if let sigs = cm.signals {
                for i in 0..<Int(cm.signal_count) {
                    free(sigs[i].name)
                    free(sigs[i].unit)
                }
                sigs.deallocate()
            }
        }
        for cm in cMappings { free(cm.original_name) }
        for ch in cComposites { free(ch.magnitude_name); free(ch.sign_name) }
        free(cMeta.schema_id); free(cMeta.source_dbc_name)
        free(cMeta.source_dbc_hash); free(cMeta.make)
        free(cMeta.model); free(cMeta.year_hint)

        guard let result else { throw CDBCError.compileFailed }
        return schemaFromC(result)
    }
}

// MARK: - DBC Adapter

public enum DBCToRawAdapter {
    public static func convert(_ dbc: DBCDatabase) -> [RawMessageDef] {
        dbc.messages.values.map { msg in
            RawMessageDef(
                id: msg.id, name: msg.name, dlc: msg.dlc, declaredRateHz: nil,
                signals: msg.signals.values.map { sig in
                    RawSignalDef(
                        name: sig.name, messageID: msg.id,
                        startBit: sig.startBit, bitLength: sig.bitLength,
                        byteOrder: sig.byteOrder, isSigned: sig.isSigned,
                        factor: sig.factor, offset: sig.offset, unit: sig.unit,
                        mux: sig.multiplexType.toMuxInfo,
                        valueTable: sig.valueDescriptions
                    )
                }
            )
        }
    }

    public static func suggestMappings(for dbc: DBCDatabase, using mapping: CDBCMapping) -> [CDBCSchemaCompiler.SignalMapping] {
        var claimed = Set<UInt16>()
        var result = [CDBCSchemaCompiler.SignalMapping]()
        for msg in dbc.messages.values.sorted(by: { $0.id < $1.id }) {
            for sig in msg.signals.values.sorted(by: { $0.startBit < $1.startBit }) {
                let c = mapping.resolve(sig.name)
                guard c != CDBC_SIGNAL_NONE, !claimed.contains(c) else { continue }
                claimed.insert(c)
                result.append(.init(originalName: sig.name, messageID: msg.id, signalID: c))
            }
        }
        return result
    }
}

// MARK: - Internal Helpers

private func schemaFromC(_ ptr: UnsafeMutablePointer<cdbc_schema_t>) -> CDBCSchema {
    let c = ptr.pointee
    var msgs = [UInt32: CompiledMessage]()
    if let m = c.messages {
        for i in 0..<Int(c.message_count) {
            let cm = CompiledMessage(m[i])
            msgs[cm.messageID] = cm
        }
    }
    return CDBCSchema(
        schemaID: c.schema_id.map { String(cString: $0) } ?? "",
        schemaVersion: c.schema_version,
        sourceDBCName: c.source_dbc_name.map { String(cString: $0) } ?? "",
        sourceDBCHash: c.source_dbc_hash.map { String(cString: $0) } ?? "",
        compiledAt: Date(timeIntervalSince1970: c.compiled_at),
        make: c.make.map { String(cString: $0) } ?? "",
        model: c.model.map { String(cString: $0) } ?? "",
        yearHint: c.year_hint.map { String(cString: $0) } ?? "",
        messages: msgs,
        contentHash: withUnsafePointer(to: &ptr.pointee.content_hash) {
            $0.withMemoryRebound(to: CChar.self, capacity: 65) { String(cString: $0) }
        },
        _cPtr: ptr
    )
}

private func dbcFromC(_ c: cdbc_dbc_database_t, name: String) -> DBCDatabase {
    var msgs = [UInt32: DBCMessage]()
    if let m = c.messages {
        for i in 0..<Int(c.message_count) {
            let cm = m[i]
            var sigs = [String: DBCSignal]()
            if let s = cm.signals {
                for j in 0..<Int(cm.signal_count) {
                    let cs = s[j]
                    let mux: DBCSignal.MultiplexType
                    switch cs.mux_type {
                    case CDBC_MUX_MULTIPLEXOR: mux = .multiplexor
                    case CDBC_MUX_MULTIPLEXED: mux = .multiplexed(Int(cs.mux_value))
                    default: mux = .none
                    }
                    var vd: [Int: String]? = nil
                    if cs.value_desc_count > 0, let vds = cs.value_descs {
                        var table = [Int: String]()
                        for k in 0..<Int(cs.value_desc_count) {
                            let label = vds[k].label.map { String(cString: $0) } ?? ""
                            table[Int(vds[k].raw_value)] = label
                        }
                        vd = table
                    }
                    let name = cs.name.map { String(cString: $0) } ?? ""
                    sigs[name] = DBCSignal(
                        name: name, startBit: Int(cs.start_bit), bitLength: Int(cs.bit_length),
                        byteOrder: Int(cs.byte_order), isSigned: cs.is_signed,
                        factor: cs.factor, offset: cs.offset, minimum: cs.minimum, maximum: cs.maximum,
                        unit: cs.unit.map { String(cString: $0) } ?? "",
                        multiplexType: mux, valueDescriptions: vd
                    )
                }
            }
            let id = cm.id
            let msgName = cm.name.map { String(cString: $0) } ?? ""
            msgs[id] = DBCMessage(id: id, name: msgName, dlc: cm.dlc, signals: sigs)
        }
    }
    return DBCDatabase(name: name, messages: msgs)
}

private extension Optional where Wrapped == String {
    func withOptionalUTF8<R>(_ body: (UnsafePointer<CChar>?, Int) -> R) -> R {
        switch self {
        case .none: return body(nil, 0)
        case .some(let s): return s.withCString { body($0, s.utf8.count) }
        }
    }
}

private extension DBCSignal.MultiplexType {
    var toMuxInfo: MuxInfo {
        switch self {
        case .none: return .none
        case .multiplexor: return .multiplexor
        case .multiplexed(let v): return .multiplexed(v)
        }
    }
}
