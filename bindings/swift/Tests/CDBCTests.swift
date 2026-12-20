/* libcdbc — Compiled DBC for CAN signal decoding.
 * Copyright (c) 2026 Race-AI. MIT License. See LICENSE file. */

import XCTest
@testable import RaceAICDBC

final class CDBCTests: XCTestCase {

    static var mapping: CDBCMapping?

    private static let data = URL(fileURLWithPath: #filePath)
        .deletingLastPathComponent() // Tests
        .deletingLastPathComponent() // swift
        .deletingLastPathComponent() // bindings
        .deletingLastPathComponent() // package root
        .appendingPathComponent("data")

    override class func setUp() {
        try? CDBCData.initialize(
            signals: data.appendingPathComponent("signals.json").path)
        mapping = try? CDBCMapping(path: data.appendingPathComponent("mappings/bench.map").path)
    }

    func testSignalName() {
        XCTAssertEqual(CDBCData.signalName(for: 1), "RPM")
        XCTAssertEqual(CDBCData.signalName(for: 2), "VehicleSpeed")
        XCTAssertNil(CDBCData.signalName(for: 999))
    }

    func testGeneratedEnumMatchesRegistry() throws {
        struct Entry: Decodable { let id: UInt16; let name: String }
        let data = try Data(contentsOf: Self.data.appendingPathComponent("signals.json"))
        let entries = try JSONDecoder().decode([Entry].self, from: data)
        XCTAssertEqual(Signal.allCases.count, entries.count)
        for entry in entries {
            let signal = try XCTUnwrap(Signal(rawValue: entry.id))
            XCTAssertEqual(String(describing: signal), entry.name)
        }
    }

    func testMappingResolve() {
        guard let map = Self.mapping else { XCTFail("No mapping"); return }
        XCTAssertEqual(map.resolve("ShaftSpeed"), 1)
        XCTAssertEqual(map.resolve("RoadSpeed"), 2)
        XCTAssertEqual(map.resolve("Unknown"), CDBC_SIGNAL_NONE)
    }

    func testSchemaAndDecode() throws {
        let cdbcDir = Self.data.appendingPathComponent("cdbc")
        let path = cdbcDir.appendingPathComponent("bench.cdbc").path
        guard let schema = CDBCSchemaReader.read(from: path) else {
            XCTFail("Failed to read schema"); return
        }
        let decoder = try CDBCDecoder(schema: schema)

        let frame: [UInt8] = [0x00, 0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70]
        let signals = decoder.decode(id: 0x000, data: frame)
        XCTAssertEqual(signals.count, 0)

        let readings = decoder.decode(id: 0x321, data: [0xE0, 0x2E, 0x58, 0x1B, 0x7B, 0, 1, 0])
        let rpm = try XCTUnwrap(readings.first { $0.signalID == Signal.RPM.rawValue })
        XCTAssertEqual(rpm.physicalValue, 3000)
        XCTAssertEqual(rpm.rawBits, 12000)
        XCTAssertEqual(decoder.currentSignalsByName["RPM"], 3000)
    }
}
