// Puffs contacts reader: finds people in the Contacts app by name, read-only, via the
// Contacts framework. A tiny app of its own, so macOS asks for (and remembers) Contacts
// access for "Puffs Contacts" (owner's yes, 21 Dec 2:08 PM). It never changes a contact.
// Output: one line per person, at most 8: name<TAB>organisation<TAB>phones<TAB>emails<TAB>addresses<TAB>birthday
// The last line is "#end" so a caller reading the output knows it is complete.
// Exit 3 = no Contacts permission (prints "#denied").
import Contacts
import Foundation

let query = String((CommandLine.arguments.dropFirst().first ?? "").prefix(100))
if query.trimmingCharacters(in: .whitespaces).isEmpty {
    print("#end")
    exit(0)
}
let store = CNContactStore()
let sem = DispatchSemaphore(value: 0)
var granted = false
store.requestAccess(for: .contacts) { ok, _ in granted = ok; sem.signal() }
_ = sem.wait(timeout: .now() + 60)
if !granted {
    print("#denied")
    exit(3)
}
let keys: [CNKeyDescriptor] = [
    CNContactFormatter.descriptorForRequiredKeys(for: .fullName),
    CNContactOrganizationNameKey as CNKeyDescriptor, CNContactPhoneNumbersKey as CNKeyDescriptor,
    CNContactEmailAddressesKey as CNKeyDescriptor, CNContactPostalAddressesKey as CNKeyDescriptor,
    CNContactBirthdayKey as CNKeyDescriptor,
]
func clean(_ s: String?) -> String {
    (s ?? "").replacingOccurrences(of: "\t", with: " ").replacingOccurrences(of: "\n", with: ", ")
}
let address = CNPostalAddressFormatter()
var found = (try? store.unifiedContacts(matching: CNContact.predicateForContacts(matchingName: query), keysToFetch: keys)) ?? []
if found.isEmpty, let first = query.split(separator: " ").first, first.count > 2 {   // "Sam's address" -> "Sam"
    found = (try? store.unifiedContacts(matching: CNContact.predicateForContacts(matchingName: String(first)), keysToFetch: keys)) ?? []
}
for c in found.prefix(8) {
    let phones = c.phoneNumbers.map { $0.value.stringValue }.joined(separator: "; ")
    let emails = c.emailAddresses.map { String($0.value) }.joined(separator: "; ")
    let places = c.postalAddresses.map { address.string(from: $0.value) }.joined(separator: "; ")
    var born = ""
    if let b = c.birthday, let m = b.month, let d = b.day {
        born = b.year.map { String(format: "%04d-%02d-%02d", $0, m, d) } ?? String(format: "--%02d-%02d", m, d)
    }
    print([clean(CNContactFormatter.string(from: c, style: .fullName)), clean(c.organizationName), clean(phones),
           clean(emails), clean(places), born].joined(separator: "\t"))
}
print("#end")
