// Puffs calendar reader: prints events from today for N days, read-only, via
// EventKit (fast, includes every account in the Calendar app, repeats expanded).
// Output: one line per event: start<TAB>end<TAB>allday(0/1)<TAB>calendar<TAB>title
// The last line is "#end" so a caller reading the output knows it is complete.
// Exit 3 = no Calendars permission (prints "#denied").
import EventKit
import Foundation

let days = max(1, min(Int(CommandLine.arguments.dropFirst().first ?? "1") ?? 1, 31))
let store = EKEventStore()
let sem = DispatchSemaphore(value: 0)
var granted = false
store.requestFullAccessToEvents { ok, _ in granted = ok; sem.signal() }
_ = sem.wait(timeout: .now() + 60)
if !granted {
    print("#denied")
    exit(3)
}
let cal = Calendar.current
let start = cal.startOfDay(for: Date())
let end = cal.date(byAdding: .day, value: days, to: start)!
let pred = store.predicateForEvents(withStart: start, end: end, calendars: nil)
let f = ISO8601DateFormatter()
f.formatOptions = [.withInternetDateTime]
f.timeZone = TimeZone.current
func clean(_ s: String?) -> String {
    (s ?? "").replacingOccurrences(of: "\t", with: " ").replacingOccurrences(of: "\n", with: " ")
}
for e in store.events(matching: pred).sorted(by: { $0.startDate < $1.startDate }) {
    print([f.string(from: e.startDate), f.string(from: e.endDate), e.isAllDay ? "1" : "0",
           clean(e.calendar?.title), clean(e.title)].joined(separator: "\t"))
}
print("#end")
