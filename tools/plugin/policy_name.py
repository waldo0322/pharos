# SPDX-License-Identifier: MIT
"""Names shared by the extension authoring and comparison commands."""
from dataclasses import dataclass
from pathlib import Path, PureWindowsPath
import ntpath
import re


def reserved_name(value):
    if hasattr(ntpath, "isreserved"):
        return ntpath.isreserved(value)
    return PureWindowsPath(value).is_reserved()


def config_prefix(ident):
    # Match core::registry::config_prefix, including the extension prefix.
    return "alg." + ident.removeprefix("ALG-").rsplit("-v", 1)[0].lower().replace("-", "_") + "."


@dataclass(frozen=True)
class PolicyName:
    stem: str

    @classmethod
    def parse(cls, value):
        stem = value.removeprefix("ext_")
        if (not re.fullmatch(r"[a-z][a-z0-9]*(?:_[a-z0-9]+)*", stem) or len(stem) > 32
                or stem.startswith("ext_") or reserved_name(stem)):
            raise ValueError(f"Invalid policy name '{value}'. Use 1 to 32 lower-case letters, digits or "
                             "single underscores between words, starting with a letter. An optional ext_ "
                             "prefix is accepted. Windows device names are reserved.")
        return cls(stem)

    @property
    def folder(self):
        return "ext_" + self.stem

    @property
    def short(self):
        # The manifest permits only letters and digits in a displayed short name.
        return self.stem.replace("_", "").upper()

    @property
    def ident(self):
        return "ALG-EXT-" + self.stem.replace("_", "-").upper() + "-v1"

    def existing_folder(self, entries):
        # Copies made by earlier generators can have the bare name on disk.
        folders = {Path(path).parent.as_posix() for e in entries for path in e.get("code", [])}
        if f"src/plugins/{self.folder}" not in folders and f"src/plugins/{self.stem}" in folders:
            return self.stem
        return self.folder
