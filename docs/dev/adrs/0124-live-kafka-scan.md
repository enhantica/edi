# ADR-0124 · Live Kafka input for a powder scan

- **Status:** Proposed
- **Date:** 2026-12-02
- **Implementation:** Implemented on the demo branch
- **Priority:** Low

## Context

Edi already treats a folder of measurements as a scan of one template experiment. Its sequential
fitter continues from recorded results and shows each fitted pattern. The demo needs to feed that
scan from a Kafka topic at the pace of an instrument.

## Decision

**Live from Kafka…** in the experiment's measured-data menu starts a native subscription for a
single powder experiment. A message contains one complete FullProf powder `.dat` file. The demo
uses a single-partition topic. The Kafka offset gives the file its unique name and fitting order.
The publisher replays the bundled D20 scan with ten seconds between messages by default.

The `kafka-broker` Pixi environment packages the Apache Kafka binary and OpenJDK for the local
demo. The broker and both clients default to IPv4 loopback at `127.0.0.1:9092`. The task creates
the demo topic and keeps Kafka storage under the checkout's build directory. The receiver and
publisher can also use an existing broker.

Edi starts a new copied scan on the first valid measurement. Later measurements are added to its
folder and fit through the existing sequential worker. Only one measurement is admitted at a time,
so a busy fitter leaves the remaining messages with Kafka. The scan table and results are the same
ones used for folder scans. Automatic fits update the existing results and chart without opening a
dialog for each measurement.

A connection reads from the oldest retained message in the topic. Disconnect stops ingestion, and a fit already
running can finish. A new connection starts a new scan. This demo uses a trusted plaintext Kafka
broker and has no saved connection or cross-session resume.

## Consequences

The native demo build enables `EDI_APP_KAFKA` and links librdkafka in the GUI host. The normal
scan loader and fitter retain ownership of the project and its results.
For fresh checkouts, `app-live-kafka` stages the matching Edi release's crysta SDK and checks its
SHA-256 before handing the archive to the standard SDK loader described in ADR-0083.

## Alternatives

An external receiver would need to coordinate its own import and fit with the open project. The
desktop subscriber uses Edi's own project session and fitting worker.
