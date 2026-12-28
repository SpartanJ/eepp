#!/usr/bin/env python3
"""An application that copies text and an image, and quits. The toolkit hands the clipboard over."""

import sys

TEXT = "eepp synthetic clipboard"


def gtk():
    import gi

    gi.require_version("Gdk", "3.0")
    gi.require_version("Gtk", "3.0")
    from gi.repository import Gdk, GLib, Gtk

    clipboard = Gtk.Clipboard.get(Gdk.SELECTION_CLIPBOARD)
    clipboard.set_text(TEXT, -1)
    clipboard.set_can_store(None)
    GLib.idle_add(Gtk.main_quit)
    Gtk.main()
    clipboard.store()


def qt():
    try:
        from PyQt6 import QtCore, QtGui, QtWidgets
    except ImportError:
        from PyQt5 import QtCore, QtGui, QtWidgets

    app = QtWidgets.QApplication(sys.argv)
    data = QtCore.QMimeData()
    data.setText(TEXT)
    data.setHtml(f"<b>{TEXT}</b>")
    image = QtGui.QImage(64, 64, QtGui.QImage.Format.Format_RGB32)
    image.fill(0x336699)
    data.setImageData(image)
    QtWidgets.QApplication.clipboard().setMimeData(data)
    QtCore.QTimer.singleShot(200, app.quit)
    app.exec()


if __name__ == "__main__":
    {"gtk": gtk, "qt": qt}[sys.argv[1]]()
