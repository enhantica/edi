# Live Kafka fitting demo

The Python replay sends measured Co₂SiO₄ powder patterns from the bundled D20 cooling scan.
The desktop app subscribes and fits the measurements sequentially.

## Start a local broker

On Apple Silicon Macs and Linux, start the broker from the Edi checkout.

```sh
pixi run kafka-broker
```

Pixi installs Kafka and Java in the dedicated broker environment. The task starts a local broker
at `127.0.0.1:9092` and creates the single-partition `easydiffraction` topic. Wait for
**Kafka is ready**, then leave the broker terminal open while you run Edi and the simulator.
Press Control+C to stop the broker. Data persists in `build/kafka-broker`.

Use the same topic and server settings if you already have a broker.

### macOS with Homebrew

```sh
brew install kafka
brew services run kafka
kafka-topics --bootstrap-server 127.0.0.1:9092 --create --if-not-exists \
  --topic easydiffraction --partitions 1 --replication-factor 1
```

[Homebrew's Kafka package](https://formulae.brew.sh/formula/kafka) includes the command-line tools
and installs Java as a dependency. When you're done, run `brew services stop kafka`.

### Docker

```sh
docker run --rm -d --name edi-kafka -p 127.0.0.1:9092:9092 apache/kafka:4.1.1
docker exec edi-kafka /opt/kafka/bin/kafka-topics.sh \
  --bootstrap-server 127.0.0.1:9092 --create --if-not-exists \
  --topic easydiffraction --partitions 1 --replication-factor 1
```

When you're done, run `docker stop edi-kafka`.

With either setup, if the topic command reports that Kafka is still starting, run it again once
the broker is ready.

## Edi

```sh
pixi run -e app app-live-kafka
```

On the first build, this task downloads the pinned crysta SDK from the Edi release if it is
missing. It verifies the download and keeps it under `build/crysta-sdk-archives` for later builds.

1. On Home, open **Co₂SiO₄ [Pnma] · D20 @ ILL** from Examples. Choose the single-pattern
   example. You can also open a working copy of
   [the single-pattern D20 project](../../docs/user/cli/pd-neut-cwl_cosio-d20/project/project.edi).
2. On the Experiment page, open the **Data file** menu for the powder experiment with **⋯**.
   If the experiment has no data, use **Load data…**. Select **Live from Kafka…**.
3. Enter `127.0.0.1:9092` and `easydiffraction`, then click **Connect**. The first message
   starts a new scan. Each new scan row shows its fit result, and the pattern view follows the
   latest fit. **Disconnect** stops reception and lets an active fit finish.

## Simulator

```sh
pixi run -e kafka kafka-replay --count 3
```

The simulator sends the first pattern immediately, then sends one pattern every ten seconds.
It prints the timestamp, file name, byte count and Kafka offset for each acknowledged message.
Omit `--count` to replay the full scan. Use `--broker`, `--topic` and `--directory` to select
another source or destination. Each message contains the bytes of one FullProf powder `.dat` file.

Edi starts each connection at the oldest message the topic still holds. Use a fresh topic
when you want a clean run. After disconnecting, you can save the project with its scan and results.
