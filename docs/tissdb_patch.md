# Patch for TissDB

`tissdb.patch` fixes five bugs in [quanta_tissu](https://github.com/drtamarojgreen/quanta_tissu) that were found while connecting Haba to it.
It is not part of this repository. It lies in the workspace, next to the `quanta_haba` and `quanta_tissu` checkouts. To apply it, in
the root of an unchanged quanta_tissu checkout:

```bash
git apply ../tissdb.patch
```

TissDB already keeps its databases in files: every write is appended to `<data-dir>/<database>/wal.log`, which is replayed when the
database is opened. The patch leaves that design and the file format as they are. A patched and an unpatched TissDB can open each other's
databases, except that an unpatched one still stops reading at the first null, date or time value.

| Bug | Seen with the unpatched server | Cause and fix |
|---|---|---|
| **A null, date or time value loses all later writes** | Four documents stored, the second with a null: one is left after a restart. | `serialize_value` wrote nothing for these types, so `WriteAheadLog::recover` failed there and stopped. They now have a serialized form. In existing logs only the unreadable document is skipped. |
| **After a crash in the middle of a write, later writes are lost** | The last entry is cut short. Documents stored after the restart are gone after the next one. | New entries were appended behind the damaged one, where recovery never gets. The damaged end is now moved to `wal.log.unreadable`. |
| **Simultaneous clients lose writes** | 8 clients store 3200 documents, all answered with success. After a restart between 644 and 3200 are left (5 runs). | The server uses one thread per connection, but `LSMTree` had no lock, so entries were mixed up in the log. It now has one. |
| **Indexes crash the server** | Segmentation fault after 209 documents with different values. Smaller indexes gave wrong answers after deletions. | `BTree` lost or kept values when nodes were split or joined. Corrected. Indexes are rebuilt on opening, so existing ones are right after a restart. |
| **`LIKE` misses text with line breaks** | `LIKE '%word%'` finds nothing in a text of three lines. A text of 400 KB ends the server. | It was turned into a regular expression, whose `.` stops at line breaks and which recurses once per character. It now compares directly. |

Each has tests that fail or crash without the fix. TissDB's own suite has 12 failures with the patch and 13 without it; none is new. One
existing test was corrected: it expected 2 instead of 3 matches for a `LIKE`.

Not included, because they are properties of the design and described in TissDB's README: documents are also held in memory, and the log is
never shortened. `docs/document_storage_proposal.md` in the quanta_tissu checkout looks at what could be done about them.

Haba's build, installers and editor do not use the patch. They build TissDB from its sources as they find them, and the editor works with
both. If the editor has already installed a TissDB, build it again after applying the patch: `haba-editor --install-tissdb`.
