"""Shared headless transport for certified live patch group acknowledgements."""

import json
from pathlib import Path


class c_live_group_control:
    """Acknowledged per-group mask; one outstanding request per session."""
    def __init__(self, folder, names):
        self.folder = Path(folder)
        self.names = set(names)
        self.sequence = 0
        self.active = None
        self.pending = True
        self.groups = {}
        self.allowed = 0
        self.expected = None

    def poll(self):
        if not self.pending:
            return False
        receipt = self.folder / f"ack-{self.sequence}.txt"
        if not receipt.is_file():
            return False
        if self.sequence == 0:
            metadata = json.loads((self.folder / "groups.json").read_bytes())
            if metadata.get("schema") != "ee-patch-groups-v1":
                raise ValueError("Invalid patch group metadata.")
            groups = {}
            allowed = 0
            for row in metadata["groups"]:
                name, bit = row["name"], row["bit"]
                if (name not in self.names or name in groups or type(bit) is not int or
                        not 0 <= bit <= 0xffffffff or (bit and (bit & (bit - 1) or allowed & bit))):
                    raise ValueError("Invalid patch group identity.")
                if row["kind"] not in ("executable", "ram") or not isinstance(row["reason"], str):
                    raise ValueError("Invalid patch group capability.")
                groups[name] = row
                allowed |= bit
            if set(groups) != self.names or allowed != metadata["allowed"]:
                raise ValueError("Prepared patch group selection differs.")
            self.groups, self.allowed, self.expected = groups, allowed, allowed
        raw = receipt.read_bytes()
        if len(raw) > 11 or not raw.endswith(b"\n") or not raw[:-1].isdigit():
            raise ValueError("Invalid live group acknowledgement.")
        mask = int(raw[:-1])
        if mask & ~self.allowed or mask != self.expected:
            raise ValueError("Live group acknowledgement differs from requested state.")
        self.active = mask
        self.pending = False
        return True

    def request(self, name, enabled):
        if self.pending or self.active is None:
            raise ValueError("Wait for the current VBlank acknowledgement.")
        bit = self.groups.get(name, {}).get("bit", 0)
        if not bit:
            raise ValueError("This group requires a restart.")
        desired = self.active | bit if enabled else self.active & ~bit
        sequence = self.sequence + 1
        target = self.folder / f"request-{sequence}.txt"
        if target.exists():
            raise ValueError("Live group request already exists.")
        temporary = target.with_suffix(".tmp")
        temporary.write_bytes(f"{desired}\n".encode("ascii"))
        temporary.rename(target)
        self.sequence, self.expected, self.pending = sequence, desired, True
