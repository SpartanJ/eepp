"""A Wayland server with seats and the data control protocols, and nothing else.

It speaks the wire protocol itself, so it needs no libraries. Tests change its state from their own
thread, and can make it do what real compositors rarely do."""

import array
import os
import socket
import struct
import threading


class Compositor:
    """Serves one client. Selections are indexed by seat and by "clipboard" or "primary"."""

    SELECTIONS = {"clipboard": 1, "primary": 3}  # The event opcodes of the device.

    def __init__(self, directory, protocols=(("ext", 1),), seats=1, primary=True):
        self.primary = primary
        self.lock = threading.RLock()
        self.changed = threading.Condition(self.lock)
        self.client = None
        self.objects = {1: ("wl_display", None)}
        self.next_id = 0xFF000000
        self.next_global = 1
        self.globals = {}
        self.registry = None
        self.fds = []
        self.selections = {}  # (seat, kind) -> ("external", {format: bytes}) or ("client", source)
        self.sources = {}  # Source id -> its formats.
        self.offers = {}  # Offer id -> its selection.
        self.bound = []  # The interface and version of each global that the client bound.
        self.held = []  # (format, fd) of the reads that the test answers.
        self.hold_reads = False
        self.ignore_selections = False
        self.cancel_selections = False
        self.answer = True
        for name, version in protocols:
            prefix = {"ext": "ext", "wlr": "zwlr"}[name]
            self.add_global(prefix + "_data_control_manager_v1", version)
        self.seats = [self.add_global("wl_seat", 7) for _ in range(seats)]
        self.path = os.path.join(directory, "wayland-test")
        self.server = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.server.bind(self.path)
        self.server.listen(1)
        self.thread = threading.Thread(target=self.serve, daemon=True)
        self.thread.start()

    # Test operations

    def close(self):
        for connection in (self.client, self.server):
            if connection:
                try:
                    connection.shutdown(socket.SHUT_RDWR)
                except OSError:
                    pass
                connection.close()
        self.thread.join(5)
        for fd in self.fds + [fd for _, fd in self.held]:
            os.close(fd)
        self.fds.clear()
        self.held.clear()

    def add_seat(self):
        with self.lock:
            self.seats.append(self.add_global("wl_seat", 7))
            return self.seats[-1]

    def remove_seat(self, seat):
        with self.lock:
            self.seats.remove(seat)
            del self.globals[seat]
            self.event(self.registry, 1, struct.pack("=I", seat))

    def finish_devices(self):
        with self.lock:
            for device in self.devices():
                self.event(device, 2)

    def copy(self, data, kind="clipboard", seat=0):
        """Another client offers data, or clears the selection if it is None."""
        with self.lock:
            self.select(
                self.seats[seat], kind, ("external", data) if data is not None else None
            )

    def request(self, format, kind="clipboard", seat=0):
        """Another client reads what the observer publishes. Returns the read end of the pipe."""
        with self.lock:
            owner, source = self.selections[self.seats[seat], kind]
            assert owner == "client"
            read_fd, write_fd = os.pipe()
            self.event(source, 0, self.string(format), [write_fd])
            os.close(write_fd)
            return read_fd

    def published(self, kind="clipboard", seat=0):
        with self.lock:
            owner, source = self.selections[self.seats[seat], kind]
            assert owner == "client"
            return list(self.sources[source])

    def wait_for(self, condition, timeout=5):
        with self.changed:
            assert self.changed.wait_for(condition, timeout), "The compositor saw no request"

    def take_held(self):
        self.wait_for(lambda: self.held)
        with self.lock:
            return self.held.pop(0)

    # Protocol

    def add_global(self, interface, version):
        name = self.next_global
        self.next_global += 1
        self.globals[name] = (interface, version)
        if self.registry:
            self.announce(name)
        return name

    def announce(self, name):
        interface, version = self.globals[name]
        self.event(
            self.registry,
            0,
            struct.pack("=I", name) + self.string(interface) + struct.pack("=I", version),
        )

    def devices(self, seat=None):
        return [
            id
            for id, (interface, value) in self.objects.items()
            if interface == "device" and seat in (None, value)
        ]

    @staticmethod
    def string(text):
        data = text.encode() + b"\0"
        return struct.pack("=I", len(data)) + data + b"\0" * (-len(data) % 4)

    def event(self, id, opcode, payload=b"", fds=()):
        message = struct.pack("=II", id, (len(payload) + 8) << 16 | opcode) + payload
        try:
            if fds:
                rights = (socket.SOL_SOCKET, socket.SCM_RIGHTS, array.array("i", fds))
                self.client.sendmsg([message], [rights])
            else:
                self.client.sendall(message)
        except OSError:
            pass

    def select(self, seat, kind, selection):
        previous = self.selections.get((seat, kind))
        self.selections[seat, kind] = selection
        if previous and previous[0] == "client" and previous != selection:
            self.event(previous[1], 1)
        for device in self.devices(seat):
            self.send_selection(device, seat, kind)
        self.changed.notify_all()

    def send_selection(self, device, seat, kind):
        selection = self.selections.get((seat, kind))
        offer = 0
        if selection:
            owner, value = selection
            offer = self.next_id
            self.next_id += 1
            self.objects[offer] = ("offer", None)
            self.offers[offer] = selection
            self.event(device, 0, struct.pack("=I", offer))
            for format in value if owner == "external" else self.sources[value]:
                self.event(offer, 0, self.string(format))
        self.event(device, self.SELECTIONS[kind], struct.pack("=I", offer))

    def serve(self):
        try:
            client, _ = self.server.accept()
        except OSError:
            return
        self.client = client
        buffer = b""
        while True:
            try:
                data, ancillary, _, _ = client.recvmsg(65536, socket.CMSG_SPACE(28 * 4))
            except OSError:
                return
            with self.lock:
                for level, type, rights in ancillary:
                    if (level, type) == (socket.SOL_SOCKET, socket.SCM_RIGHTS):
                        fds = array.array("i")
                        fds.frombytes(rights)
                        self.fds.extend(fds)
                if not data:
                    return
                buffer += data
                while self.answer and len(buffer) >= 8:
                    id, header = struct.unpack_from("=II", buffer)
                    if len(buffer) < header >> 16:
                        break
                    self.handle(id, header & 0xFFFF, buffer[8 : header >> 16])
                    buffer = buffer[header >> 16 :]
                self.changed.notify_all()

    def read_string(self, payload, offset=0):
        (size,) = struct.unpack_from("=I", payload, offset)
        text = payload[offset + 4 : offset + 3 + size].decode()
        return text, offset + 4 + size + -size % 4

    def handle(self, id, opcode, payload):
        interface, value = self.objects[id]
        ids = struct.unpack(f"={len(payload) // 4}I", payload[: len(payload) // 4 * 4])
        name = (interface, opcode)
        if name == ("wl_display", 0):  # sync
            self.event(ids[0], 0, struct.pack("=I", 0))
            self.event(1, 1, struct.pack("=I", ids[0]))
        elif name == ("wl_display", 1):  # get_registry
            self.registry = ids[0]
            self.objects[ids[0]] = ("registry", None)
            for name in self.globals:
                self.announce(name)
        elif name == ("registry", 0):  # bind
            bound, offset = self.read_string(payload, 4)
            version, new_id = struct.unpack_from("=II", payload, offset)
            self.bound.append((bound, version))
            self.objects[new_id] = (
                ("seat", ids[0]) if bound == "wl_seat" else ("manager", version)
            )
        elif name == ("manager", 0):  # create_data_source
            self.objects[ids[0]] = ("source", None)
            self.sources[ids[0]] = []
        elif name == ("manager", 1):  # get_data_device
            seat = self.objects[ids[1]][1]
            self.objects[ids[0]] = ("device", seat)
            self.send_selection(ids[0], seat, "clipboard")
            if self.primary:
                self.send_selection(ids[0], seat, "primary")
        elif name in (("device", 0), ("device", 2)):  # set_selection, set_primary_selection
            if self.cancel_selections:
                self.event(ids[0], 1)
            elif not self.ignore_selections:
                kind = "primary" if opcode else "clipboard"
                self.select(value, kind, ("client", ids[0]) if ids[0] else None)
        elif name == ("source", 0):  # offer
            self.sources[id].append(self.read_string(payload)[0])
        elif name == ("offer", 0):  # receive
            self.receive(self.offers[id], self.read_string(payload)[0], self.fds.pop(0))
        elif opcode == 1 and interface in ("device", "source", "offer"):  # destroy
            del self.objects[id]
            if id < 0xFF000000:
                self.event(1, 1, struct.pack("=I", id))
        else:
            raise AssertionError(f"Unexpected request {name}")

    def receive(self, selection, format, fd):
        owner, value = selection
        if self.hold_reads:
            self.held.append((format, fd))
        elif owner == "client":
            self.event(value, 0, self.string(format), [fd])
            os.close(fd)
        else:
            # In a thread, because the pipe can hold less than the data.
            threading.Thread(target=self.write, args=(fd, value[format]), daemon=True).start()

    @staticmethod
    def write(fd, data):
        with os.fdopen(fd, "wb", 0) as pipe:
            try:
                while data:
                    data = data[pipe.write(data) :]
            except BrokenPipeError:
                pass
