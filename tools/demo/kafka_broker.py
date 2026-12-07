#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Start a local Kafka broker and provision the topic used by the Edi demo."""

import fcntl
import os
import signal
import subprocess
import sys
import time
from pathlib import Path

from confluent_kafka import KafkaException
from confluent_kafka.admin import AdminClient, NewTopic
from kafka_replay import BROKER, TOPIC

CONFIG = Path(__file__).with_name('kafka.properties').resolve()
STATE = CONFIG.parents[2] / 'build/kafka-broker'


def _prepare_storage(kafka: Path, environment: dict[str, str]) -> str:
    metadata = STATE / 'data/meta.properties'
    if not metadata.is_file():
        storage = [str(kafka / 'kafka-storage.sh')]
        cluster_id = subprocess.check_output(
            [*storage, 'random-uuid'], cwd=STATE, env=environment, text=True
        ).strip()
        subprocess.run(
            [*storage, 'format', '--standalone', '-t', cluster_id, '-c', str(CONFIG)],
            cwd=STATE,
            env=environment,
            check=True,
        )
    for line in metadata.read_text().splitlines():
        if line.startswith('cluster.id='):
            return line.removeprefix('cluster.id=')
    raise RuntimeError(f'No cluster ID in {metadata}')


def _provision(server: subprocess.Popen, cluster_id: str) -> None:
    admin = AdminClient({'bootstrap.servers': BROKER, 'log_level': 0})
    deadline = time.monotonic() + 30
    while time.monotonic() < deadline:
        if server.poll() is not None:
            raise RuntimeError('Kafka exited during startup')
        try:
            metadata = admin.list_topics(timeout=1)
        except KafkaException:
            continue
        if metadata.cluster_id != cluster_id:
            raise RuntimeError(f'Another Kafka broker is already running on {BROKER}')
        existing = metadata.topics.get(TOPIC)
        if existing is None:
            created = admin.create_topics([NewTopic(TOPIC, 1, 1)], request_timeout=8)
            created[TOPIC].result()
        elif existing.error or len(existing.partitions) != 1:
            raise RuntimeError(f'The {TOPIC} topic must have one partition')
        return
    raise TimeoutError(f'Kafka did not start listening on {BROKER}')


def _serve(prefix: Path) -> int:
    kafka = prefix / 'share/apache-kafka/bin'
    environment = os.environ | {
        'JAVA_HOME': str(prefix / 'lib/jvm'),
        'LOG_DIR': str(STATE / 'logs'),
    }
    environment.setdefault('KAFKA_HEAP_OPTS', '-Xms256m -Xmx512m')
    cluster_id = _prepare_storage(kafka, environment)
    print(f'Starting local Kafka at {BROKER}')
    with subprocess.Popen(
        [str(kafka / 'kafka-server-start.sh'), str(CONFIG)],
        cwd=STATE,
        env=environment,
    ) as server:
        try:
            _provision(server, cluster_id)
            print(f'Kafka is ready at {BROKER}. Topic: {TOPIC}. Press Ctrl+C to stop.')
            return server.wait()
        finally:
            if server.poll() is None:
                server.terminate()
                try:
                    server.wait(timeout=15)
                except subprocess.TimeoutExpired:
                    server.kill()


def _interrupt(_signum: int, _frame) -> None:
    raise KeyboardInterrupt


def _main() -> int:
    signal.signal(signal.SIGTERM, _interrupt)
    try:
        STATE.mkdir(parents=True, exist_ok=True)
        with (STATE / 'launcher.lock').open('a') as lock:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            return _serve(Path(os.environ['CONDA_PREFIX']))
    except BlockingIOError:
        print('The Kafka demo broker is already starting or running.', file=sys.stderr)
    except KeyboardInterrupt:
        return 130
    except (OSError, KafkaException, RuntimeError, subprocess.CalledProcessError) as error:
        print(f'Kafka broker stopped: {error}', file=sys.stderr)
    return 1


if __name__ == '__main__':
    sys.exit(_main())
