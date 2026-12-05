import unittest

import numpy as np
import pandas as pd

import orderflow_engine as oe


def ts(hhmmssmmm):
    return hhmmssmmm * 1_000_000


EVENT_DTYPE = np.dtype(
    [
        ("timestamp", "<u8"), ("seq", "<u8"), ("order_id", "<u8"),
        ("price", "<i8"), ("volume", "<i8"), ("type", "u1"), ("side", "i1"),
    ], align=True,
)


def events(rows):
    result = np.zeros(len(rows), dtype=EVENT_DTYPE)
    for i, row in enumerate(rows):
        result[i] = row
    return result


def add(timestamp, seq, order_id, price, volume, side):
    side_value = 1 if side == oe.Side.BUY else -1
    return (timestamp, seq, order_id, price, volume, 1, side_value)


class OrderflowEngineTest(unittest.TestCase):
    def test_imports_and_columns(self):
        self.assertEqual(len(oe.FEATURE_COLUMNS), 19)
        self.assertEqual(len(oe.SNAPSHOT_COLUMNS), 21)
        self.assertEqual(oe.SNAPSHOT_COLUMNS[:2], ["timestamp", "seq"])
        self.assertEqual(np.dtype(EVENT_DTYPE).itemsize, 48)

    def test_empty_inputs(self):
        snapshots = oe.extract_features(events([]))
        self.assertEqual(len(snapshots), 0)
        self.assertEqual(snapshots.dtype.names, tuple(oe.SNAPSHOT_COLUMNS))
        self.assertEqual(snapshots.dtype.itemsize, 160)
        columns = oe.extract_features_columns(events([]))
        self.assertEqual(set(columns), set(oe.SNAPSHOT_COLUMNS))
        self.assertTrue(all(len(values) == 0 for values in columns.values()))

    def test_order_book_extract_snapshot(self):
        book = oe.OrderBook()
        record = oe.PyEventRecord()
        record.timestamp, record.seq, record.order_id = ts(93_000_000), 1, 1
        record.price, record.volume, record.type, record.side = 10_000, 100, oe.EventType.ADD, oe.Side.BUY
        book.apply(record)
        snapshot = book.extract_snapshot(record.timestamp, record.seq)
        self.assertEqual(snapshot.best_bid, 10_000)
        self.assertEqual(snapshot.mid_price, 0.0)  # one-sided sentinel

    def test_structured_and_columns_parity(self):
        data = events([
            add(ts(93_000_000), 1, 1, 10_000, 100, oe.Side.BUY),
            add(ts(93_000_500), 2, 2, 10_100, 200, oe.Side.SELL),
            add(ts(93_003_000), 3, 3, 9_900, 300, oe.Side.BUY),
        ])
        snapshots = oe.extract_features(data, snapshot_interval_ms=3000)
        columns = oe.extract_features_columns(data, snapshot_interval_ms=3000)
        self.assertEqual(set(columns), set(oe.SNAPSHOT_COLUMNS))
        for name in oe.SNAPSHOT_COLUMNS:
            np.testing.assert_array_equal(snapshots[name], columns[name])

    def test_minute_boundary_sampling(self):
        data = events([
            add(ts(93_059_500), 1, 1, 10_000, 100, oe.Side.BUY),
            add(ts(93_100_000), 2, 2, 10_100, 100, oe.Side.SELL),
        ])
        snapshots = oe.extract_features(data, snapshot_interval_ms=60_000)
        self.assertEqual(len(snapshots), 2)
        self.assertEqual(snapshots[0]["timestamp"], ts(93_059_500))
        self.assertEqual(snapshots[1]["timestamp"], ts(93_100_000))

    def test_dual_ended_auction_exclusion(self):
        data = events([
            add(ts(92_000_000), 1, 1, 10_000, 100, oe.Side.BUY),
            add(ts(92_000_000), 2, 2, 10_100, 100, oe.Side.SELL),
            add(ts(93_000_000), 3, 3, 9_900, 50, oe.Side.BUY),
            add(ts(145_658_000), 4, 4, 9_800, 50, oe.Side.BUY),
            add(ts(145_705_000), 5, 5, 9_700, 50, oe.Side.BUY),
            add(ts(145_800_000), 6, 6, 9_600, 50, oe.Side.BUY),
        ])
        snapshots = oe.extract_features(data, snapshot_interval_ms=3000)
        self.assertGreaterEqual(len(snapshots), 1)
        self.assertTrue(np.all(snapshots["timestamp"] >= ts(93_000_000)))
        self.assertTrue(np.all(snapshots["timestamp"] < ts(145_700_000)))
        self.assertIn(ts(145_658_000), snapshots["timestamp"])

    def test_only_good_crossed_book_filter(self):
        data = events([
            add(ts(93_000_000), 1, 1, 10_000, 100, oe.Side.BUY),
            add(ts(93_001_000), 2, 2, 10_100, 100, oe.Side.SELL),
            add(ts(93_004_000), 3, 3, 10_200, 100, oe.Side.BUY),
        ])
        all_snapshots = oe.extract_features(data, snapshot_interval_ms=3000, only_good=False)
        clean_snapshots = oe.extract_features(data, snapshot_interval_ms=3000, only_good=True)
        self.assertTrue(np.any(all_snapshots["spread"] <= 0))
        self.assertTrue(np.all(clean_snapshots["spread"] >= 0))

    def test_dataframe_and_one_minute_floor(self):
        data = events([
            add(ts(93_000_000), 1, 1, 10_000, 100, oe.Side.BUY),
            add(ts(93_000_000), 2, 2, 10_100, 100, oe.Side.SELL),
            add(ts(93_030_000), 3, 3, 9_900, 100, oe.Side.BUY),
            add(ts(93_100_000), 4, 4, 9_800, 100, oe.Side.BUY),
        ])
        snapshots = oe.extract_features(data, snapshot_interval_ms=3000)
        frame = pd.DataFrame(snapshots)
        self.assertEqual(list(frame.columns), list(oe.SNAPSHOT_COLUMNS))
        frame["time"] = pd.to_timedelta(frame["timestamp"] // 1_000_000, unit="ms")
        aggregated = frame.groupby(frame["time"].dt.floor("1min")).last()
        self.assertGreaterEqual(len(aggregated), 2)


if __name__ == "__main__":
    unittest.main()
