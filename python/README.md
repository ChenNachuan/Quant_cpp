# Python bindings

`orderflow_engine` is a pybind11 extension for replaying normalized L2/L3 events
and emitting NumPy structured `BookSnapshot` arrays. Each row is the fixed 160-byte
C++ POD and has `SNAPSHOT_COLUMNS` (`timestamp`, `seq`, plus 19 feature columns).

## Build and test

From the repository root:

```bash
/Applications/CLion.app/Contents/bin/cmake/mac/aarch64/bin/cmake --preset python-release
/Applications/CLion.app/Contents/bin/cmake/mac/aarch64/bin/cmake --build build/python-release -j
PYTHONPATH=build/python-release/python python3 -m unittest discover -s python/tests -v
```

`QUANT_CPP_BUILD_PYTHON=ON` enables the extension. CMake first finds a locally
installed pybind11 and otherwise fetches pybind11 v3.0.1, which supports Python 3.14.

## API

```python
import numpy as np
import orderflow_engine as oe

# A C-aligned 48-byte structured array: timestamp, seq, order_id, price,
# volume, type (1=ADD), side (1=BUY, -1=SELL).
events = np.zeros(2, dtype=np.dtype([
    ("timestamp", "<u8"), ("seq", "<u8"), ("order_id", "<u8"),
    ("price", "<i8"), ("volume", "<i8"), ("type", "u1"), ("side", "i1"),
], align=True))
snaps = oe.extract_features(events, snapshot_interval_ms=3_000)
columns = oe.extract_features_columns(events)
```

`extract_features` returns a NumPy structured array; it can be passed directly to
`pandas.DataFrame`. `extract_features_columns` returns an equivalent mapping of
column names to NumPy arrays. Both release the GIL while rebuilding and sampling.

| `tick_size` | Instrument |
| ---: | --- |
| `100` | Stock (default) |
| `10` | ETF |

`mid_price == 0.0` is the sentinel for an empty or one-sided book. By default,
sampling is restricted to continuous trading `[09:30, 14:57)`; the final valid
bucket is flushed before a closing-auction event. `only_good=True` (the default)
keeps only healthy, non-crossed order-book snapshots. Set it to `False` when
diagnosing input anomalies.

## Quant_Platform contract

The host platform normalizes source records in `data/orderflow_cleaner.py`, exports
the C-aligned event stream in `data/orderflow_export.py`, then calls this extension.
`research/factor_library/lob_factors.py` owns 3-second-to-minute resampling and
factor definitions. The binding contract is: normalized integer prices/volumes in,
`SNAPSHOT_COLUMNS` structured rows out; timestamps use the engine's intraday
`HHMMSSmmm * 1e6` nanosecond encoding.
