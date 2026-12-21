Rows of `tools/source_check.py`'s report a reader has settled, one file per reading area
(`collision.csv`, `squad.csv`, ...), so that two readers never edit one file. Each file has the
header `address,kind,side,value,note` and its rows sorted by address, kind, side and value;
`tools/source_check.py --sort-settled` sorts them. See `docs/source-check.md`.
