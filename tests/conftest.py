# SPDX-License-Identifier: MIT
import os
from pathlib import Path

import pytest

from board import Board


def start(tmp_path_factory, name, **options):
    images = Path(os.environ.get("IMAGES", "output/images"))
    if not (images / "sdcard.img").exists():
        pytest.exit(f"no sdcard.img in {images}, set IMAGES", 2)
    board = Board(images, tmp_path_factory.mktemp(name), **options)
    try:
        yield board
    finally:
        board.close()
        if "LOGS" in os.environ:
            Path(os.environ["LOGS"], f"{name}.log").write_text(board.log)


@pytest.fixture(scope="module")
def board(tmp_path_factory):
    yield from start(tmp_path_factory, "board")


@pytest.fixture(scope="module")
def breakable_board(tmp_path_factory):
    yield from start(tmp_path_factory, "breakable", breakable_sensor=True)
