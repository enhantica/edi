#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Replay measured powder diffraction patterns to Edi's live Kafka input."""

import argparse
import math
import sys
import time
from pathlib import Path

from confluent_kafka import KafkaException, Producer

BROKER = '127.0.0.1:9092'
TOPIC = 'easydiffraction'
SCAN = (
    Path(__file__).resolve().parents[2]
    / 'docs/user/cli/pd-neut-cwl_cosio-d20_scan-162f/project/experiments/d20_scan'
)


def _send(producer: Producer, topic: str, file: Path) -> tuple[int, int]:
    delivery = []
    data = file.read_bytes()
    producer.produce(
        topic,
        value=data,
        key=file.name,
        on_delivery=lambda error, message: delivery.append((error, message)),
    )
    if producer.flush(6) or not delivery:
        raise RuntimeError(f'Kafka did not acknowledge {file.name}')
    error, message = delivery[0]
    if error is not None:
        raise KafkaException(error)
    return len(data), message.offset()


def _replay(broker: str, topic: str, files: list[Path], interval: float) -> None:
    producer = Producer({
        'bootstrap.servers': broker,
        'enable.idempotence': True,
        'message.timeout.ms': 5000,
    })
    destination = producer.list_topics(timeout=5).topics.get(topic)
    if destination is None or destination.error or len(destination.partitions) != 1:
        raise RuntimeError(f'Create a one-partition topic named {topic} on {broker}')
    print(f'Replaying {len(files)} patterns to {topic} on {broker}, every {interval:g} seconds')
    for index, file in enumerate(files, start=1):
        byte_count, offset = _send(producer, topic, file)
        now = time.strftime('%H:%M:%S')
        print(
            f'{now}  Sent {index}/{len(files)}  {file.name}  ({byte_count} bytes, offset {offset})'
        )
        if index < len(files):
            time.sleep(interval)
    print('Kafka replay finished')


def _main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--broker', default=BROKER, help='Kafka bootstrap server')
    parser.add_argument('--topic', default=TOPIC, help='Existing single-partition topic')
    parser.add_argument('--directory', type=Path, default=SCAN, help='FullProf powder .dat folder')
    parser.add_argument('--interval', type=float, default=10, help='Seconds between patterns (10)')
    parser.add_argument('--count', type=int, help='Limit the number of patterns')
    args = parser.parse_args()
    if not math.isfinite(args.interval) or args.interval <= 0:
        parser.error('--interval must be positive')
    if args.count is not None and args.count < 1:
        parser.error('--count must be positive')

    files = sorted(path for path in args.directory.glob('*.dat') if path.is_file())[: args.count]
    if not files:
        parser.error(f'No .dat files in {args.directory}')
    try:
        _replay(args.broker, args.topic, files, args.interval)
    except (OSError, KafkaException, RuntimeError) as error:
        print(f'Kafka replay stopped: {error}', file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        print('\nKafka replay stopped')
        return 130
    return 0


if __name__ == '__main__':
    sys.exit(_main())
