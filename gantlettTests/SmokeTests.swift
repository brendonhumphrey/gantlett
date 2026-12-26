import Foundation
import Testing
@testable import gantlett

struct SmokeTests {
    @Test func sampleOpens() throws {
        let data = try Data(contentsOf: TestSupport.sampleURL)
        let project = try ChartFileFormat.decode(data)
        #expect(project.sheets.count >= 1)
    }
}
