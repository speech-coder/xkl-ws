# nb-ws: sharing and merging annotations (v1 → v2)

**Status:** v1 scope decided. Of the v1 choices that cannot be retrofitted,
§2.0 (project and version ids) is decided; §2.1–§2.5 are open. v2 is open.

One of the project's goals is that annotations can be shared with anyone in the
world, and that local work merges with remote work. That is a distributed-data
problem, not a storage problem, and most of its difficulty is in identity and
reconciliation rather than in the database.

Companion to [`xkl-arrow-schema.md`](xkl-arrow-schema.md) §8, which settles
where annotations live. This document is about what happens when two people
have edited the same thing.

---

## 1. v1 — local, single user

**Scope:** BadgerDB for analysis batches, SQLite for annotations, both local,
both invisible to the user. Local corpus search. No accounts, no sharing, no
merge.

This is the right first target. It is genuinely useful on its own — the Motif
xkl it replaces was also single-user and local — and it defers every hard
question below without painting them into a corner, *provided* §2 is honoured.

## 2. The v1 decisions that cannot wait

These are cheap now and impossible later. Everything else in this document can
be deferred; these cannot, because data created without them can never be
merged retroactively.

> **Decided so far:** §2.0 (project and version ids). §2.1–§2.5 remain open.

### 2.0 Project ids and version ids are UUIDs — **decided**

Every `project_id` and every version carries a stable, globally unique id.

**Project id.** A UUID, paired with a separate human-readable name that may
change freely. The UUID is identity; the name is a label. Without this, two
labs both holding `project-1` collide the moment they exchange anything. Users
should never see the UUID.

**Version id.** This one earns its place for a reason worth stating: a
monotonic integer version is meaningful only within a single replica. Alice's
`v4` and Bob's `v4` are unrelated objects, so `base_rev` (§2.3) — "which remote
revision was this derived from?" — is not expressible with counters. A globally
unique version id makes it a direct pointer.

**Use UUIDv7 or ULID, not UUIDv4.** The KV key in
[`xkl-arrow-schema.md`](xkl-arrow-schema.md) §7.1 is

```
<project_id>\0<layer_id>\0<version>\0<t0:u64 BE>
```

and the version component is fixed-width big-endian *precisely so that
lexicographic order is version order*. That is what makes "current version over
this viewport" one contiguous scan and "retain the last N" a prefix delete.
UUIDv4 is random and would break both. UUIDv7 (RFC 9562) and ULID both carry a
timestamp in their high bits, so they are globally unique **and** sort by
creation time; the key design survives unchanged with a wider version field.

Keep a small local integer alongside the version id purely for display — an
undo menu should read "version 3", not `018f3a2b-...`.

**What this does not solve.** Project and version ids identify documents and
revisions. They say nothing about individual annotations, so they do not make
merge decidable on their own — §2.1 is still required and is still the item
that cannot be retrofitted.

### 2.1 Every annotation needs a stable, globally unique id

Assign a UUIDv4 (or ULID) at creation. Preserve it across every edit, export,
and sync.

Without it, merge is undecidable. If Alice has `apple` at `[16000, 32000)` and
Bob has `apple` at `[16160, 32000)`, there is no way to know whether that is one
annotation whose boundary Bob nudged, or two annotations that happen to be
near each other. A human can guess; software cannot. With ids, it is not a
guess.

This is the single most important item in this document. Annotations created in
v1 without ids are permanently unmergeable.

### 2.2 Every annotation needs provenance

```
created_by     stable author id (in v1: a local user handle or machine id)
created_at     RFC3339
modified_by
modified_at
tool           "xkl-ws/0.6" - what produced it
```

Needed for attribution in shared corpora, for merge policy ("prefer the
phonetician's boundary over the aligner's"), and for the audit trail research
reproducibility requires. Backfilling it is impossible: the information is gone
the moment the edit happens.

### 2.3 Reserve a sync base pointer

```
rev            monotonic local revision of this annotation
base_rev       the remote revision this was derived from; NULL if never synced
```

Unused in v1, but reserving the columns means v2 does not require a migration
that guesses at history. `base_rev` is what makes a **three-way** merge possible
(§4.2) rather than a lossy two-way one.

### 2.4 The N=3 undo window must not evict the sync base

[`xkl-arrow-schema.md`](xkl-arrow-schema.md) §7.1 keeps the last three
revisions for undo. That policy is fine for undo and wrong for sync: a user who
works offline for a week may be dozens of revisions past the version they last
synced, and three-way merge needs that common ancestor.

**Rule:** retention is `max(N most recent, the last synced base)`. The sync base
is pinned until the next successful sync replaces it. Cheap — one extra row per
annotation — and without it, any long offline period silently degrades merges
to two-way.

### 2.5 Consent and licence travel with the waveform

Speech recordings are personal data, and in many jurisdictions biometric
personal data. "Share with anyone in the world" is a legal question before it is
a technical one, and research labs will not adopt a tool that makes it easy to
do the wrong thing.

Carry per-waveform, from v1:

```
licence        SPDX-style identifier or free text
consent        what the speaker agreed to: research use, redistribution,
               public release, derived-data only, ...
retention      any expiry the consent carries
```

v1 only needs to *store* and display these. v2 enforces them at the share
boundary. But a corpus recorded in v1 without them cannot later be shared with
confidence, because nobody will know what was agreed.

*This is a flag to get proper advice on, not advice.* The engineering point is
narrow: the fields must exist from the start.

---

## 3. v2 — the value proposition for labs

Multi-user, multi-corpus, shareable, mergeable. This is what makes the tool
interesting to a research group rather than to an individual.

### 3.1 Decisions required, roughly in dependency order

**D1. Central or federated?**
A single hosted service everyone joins, or independent instances that sync
peer-to-peer (the Mastodon/ActivityPub shape). Central is dramatically simpler —
one identity namespace, one conflict domain, one operator. Federated matches how
research labs actually work (institutional data governance, data that may not
leave a country) and is a much larger build. **Everything downstream depends on
this answer.**

**D2. Identity.** Accounts and authentication. Research labs will expect
institutional SSO — eduGAIN/Shibboleth in Europe, InCommon in the US — rather
than a bespoke login. ORCID is worth considering as a durable researcher
identifier that survives changing institutions.

**D3. Authorization.** Per-corpus roles (owner / editor / annotator / reader),
visibility (private, lab, public), and whether annotation rights can be granted
separately from recording access — they usually should be, since annotating
does not require the right to redistribute audio.

**D4. Corpus as a first-class object.** v1 has projects; v2 needs corpora with
an owner, members, a licence, a schema, and a citable identifier. Published
corpora probably want DOIs.

**D5. Schema agreement across parties.** [`xkl-arrow-schema.md`] and the design
notes make schemas client-owned and the server schema-agnostic, which is right
for a single lab. Sharing forces a weaker but non-zero requirement: two parties
merging annotations must at least agree on *tier names and label vocabularies*,
or the merge is meaningless. Options: a registry of published schemas, or
declared compatibility between schema versions, or merge only within an
identical `schema: {name, version}`.

**D6. Merge policy.** §4.

**D7. Sync protocol.** Incremental (changed-since-token), resumable, and
bandwidth-aware — annotations are small but a lab syncing 10,000 recordings
still wants a delta, not a full pull.

**D8. Conflict resolution UI.** Whatever the merge algorithm, some conflicts
need a human. That is real work in `xkl-svelte-ui` and is usually
underestimated.

**D9. Audit trail.** Distinct from versioning: who did what, when, immutably,
for reproducibility and for disputes.

**D10. Moderation and trust.** If annotations are shared globally, whose
annotations do you trust? Signed contributions, reputation, or curated corpora
only.

---

## 4. Merging, specifically

The hard part, and the one worth designing before writing code.

### 4.1 Merge at the annotation, not the file

File-level merge conflicts constantly — any two edits to the same sentence
collide. Annotation-level merge almost never conflicts, because two people
editing different words in the same utterance are touching disjoint objects.

This is only possible given §2.1's stable ids. With them, a sync is a set
comparison over ids, not a diff over text.

### 4.2 Three-way, using the sync base

For each annotation id, compare `local`, `remote`, and `base` (the last common
ancestor, §2.3):

| local | remote | outcome |
|---|---|---|
| unchanged | changed | take remote |
| changed | unchanged | take local |
| unchanged | unchanged | nothing |
| changed | changed, identically | nothing |
| changed | changed, differently | **conflict → human** |
| deleted | changed | **conflict → human** |
| created | — | take local (new id, no collision possible) |

Only the last three rows need a person, and in practice they are rare. This is
git's model, and it works for the same reason: fine-grained objects with stable
identity.

### 4.3 Why not CRDTs

Automatic, conflict-free merge is attractive and is the obvious thing to reach
for. Two reasons to resist it here:

- **The conflicts that matter are semantic, not structural.** If two
  phoneticians disagree on where a burst begins, a CRDT will merge that into
  *an* answer deterministically — and silently discard a genuine scientific
  disagreement that a human should see. Automatic resolution is a feature for
  a text editor and a bug for measurement data.
- **It constrains the data model everywhere**, permanently, in exchange for
  removing a rare interaction.

If realtime co-editing of one utterance ever becomes a requirement, revisit —
that is the case CRDTs are genuinely for.

### 4.4 What "identical" means for an interval

Merge needs an equality test, and float times would make it unreliable. Because
timing is canonical integer samples
([`xkl-arrow-schema.md`](xkl-arrow-schema.md) §1), two boundaries are equal or
they are not — no tolerance, no drift. This is a case where a decision taken
for a different reason (frame alignment) pays off again.

Two annotations with the same id are *unchanged* iff `t0`, `t1`, `label` and
`attrs` all compare equal.

### 4.5 Cross-rate merge

Two labs may hold the same recording at different canonical rates (10 kHz and
16 kHz — see C10). Sample indices are then not comparable. Merge must either
refuse across differing `xkl.sample_rate`, or convert via the rate in schema
metadata and accept rounding at boundaries. **Refusing is the safer default**;
converting silently would reintroduce exactly the drift §1.3 exists to prevent.

---

## 5. Suggested sequencing

| | Scope |
|---|---|
| **v1** | Local SQLite + BadgerDB, single user, local corpus search. Ship §2 in full. |
| **v1.5** | Export/import a corpus as a file — annotations plus provenance. Gets sharing-by-email working, exercises the id and provenance machinery, and needs no server. |
| **v2.0** | Central server (D1 = central), accounts, per-corpus permissions, push/pull sync with three-way merge and a conflict UI. |
| **v2.x** | Federation, DOIs, cross-institution trust — only if demand is real. |

The v1.5 step is worth calling out: a file-based export/import round trip
exercises identity, provenance and merge logic with none of the server
complexity, and it is genuinely useful to a lab that just wants to send a
colleague their annotations. It is the cheapest possible test of whether the
§2 groundwork was right.
