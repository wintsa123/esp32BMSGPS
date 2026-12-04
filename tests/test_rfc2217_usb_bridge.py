import importlib.util
import io
import logging
import threading
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from unittest import mock


SCRIPT = Path(__file__).resolve().parents[1] / "scripts" / "esp_rfc2217_usb_bridge.py"
SPEC = importlib.util.spec_from_file_location("rfc2217_usb_bridge", SCRIPT)
BRIDGE = importlib.util.module_from_spec(SPEC)
assert SPEC.loader is not None
SPEC.loader.exec_module(BRIDGE)


class SerialStub:
    dtr = True


def manager_stub():
    manager = object.__new__(BRIDGE.UsbSerialJtagPortManager)
    manager.serial = SerialStub()
    manager._download_reset_armed = False
    manager._ignore_download_release = False
    resets = []
    manager._run_reset = lambda _strategy, name: resets.append(name)
    manager._acknowledge_control = lambda _control: None
    return manager, resets


def control(manager, value):
    manager._telnet_process_subnegotiation(
        BRIDGE.COM_PORT_OPTION + BRIDGE.SET_CONTROL + value
    )


def socket_stub():
    connection = mock.MagicMock()
    connection.__enter__.return_value = connection
    connection.__exit__.side_effect = lambda *_exc: connection.close()
    return connection


class Rfc2217UsbBridgeTest(unittest.TestCase):
    def test_monitor_open_does_not_reset_the_s3(self):
        manager, resets = manager_stub()

        control(manager, BRIDGE.SET_CONTROL_DTR_ON)
        control(manager, BRIDGE.SET_CONTROL_RTS_ON)

        self.assertEqual(resets, [])

    def test_download_reset_does_not_consume_the_following_hard_reset(self):
        manager, resets = manager_stub()

        control(manager, BRIDGE.SET_CONTROL_DTR_OFF)
        control(manager, BRIDGE.SET_CONTROL_DTR_ON)
        control(manager, BRIDGE.SET_CONTROL_RTS_OFF)
        control(manager, BRIDGE.SET_CONTROL_RTS_ON)
        control(manager, BRIDGE.SET_CONTROL_RTS_OFF)

        self.assertEqual(resets, ["usb_download_reset", "usb_hard_reset"])

    def test_legacy_one_client_flag_is_rejected(self):
        with (
            mock.patch("sys.argv", [SCRIPT.name, "COM7", "--one-client"]),
            mock.patch.object(BRIDGE.serial, "serial_for_url") as create_serial,
            mock.patch.object(BRIDGE.socket, "socket") as create_socket,
            redirect_stderr(io.StringIO()) as stderr,
            self.assertRaises(SystemExit) as exit_error,
        ):
            BRIDGE.main()

        self.assertEqual(exit_error.exception.code, 2)
        self.assertIn("--one-client", stderr.getvalue())
        create_serial.assert_not_called()
        create_socket.assert_not_called()

    def test_listener_survives_serial_open_failure_and_reopens_for_later_clients(self):
        failure = BRIDGE.serial.SerialException("could not open COM7: device unavailable")
        serial_port = mock.Mock(is_open=False)
        serial_port.name = "COM7"
        server_socket = socket_stub()
        clients = [socket_stub() for _ in range(3)]
        accepted = []
        closed_sessions = []
        virtual_ip = "172.24.96.1"
        output = io.StringIO()

        def accept():
            server_socket.listen.assert_called_once()
            server_socket.close.assert_not_called()
            self.assertEqual(serial_port.open.call_count, len(accepted))
            self.assertFalse(serial_port.is_open)
            if accepted:
                accepted[-1].close.assert_called_once_with()
            if len(accepted) == len(clients):
                raise KeyboardInterrupt
            client = clients[len(accepted)]
            accepted.append(client)
            return client, ("127.0.0.1", 12345)

        def open_serial():
            if len(accepted) == 1:
                raise failure
            serial_port.is_open = True

        def close_serial():
            if serial_port.is_open:
                closed_sessions.append(accepted[-1])
            serial_port.is_open = False

        server_socket.accept.side_effect = accept
        serial_port.open.side_effect = open_serial
        serial_port.close.side_effect = close_serial

        with (
            mock.patch("sys.argv", [SCRIPT.name, "COM7", "-p", "22217"]),
            mock.patch.object(BRIDGE.serial, "serial_for_url", return_value=serial_port) as factory,
            mock.patch.object(BRIDGE.socket, "socket", return_value=server_socket) as create_socket,
            mock.patch.object(BRIDGE.socket, "gethostname", return_value="virtual-host") as hostname,
            mock.patch.object(BRIDGE.socket, "gethostbyname", return_value=virtual_ip) as host_address,
            mock.patch.object(BRIDGE, "UsbSerialJtagRedirector", autospec=True) as redirector,
            redirect_stdout(output),
            self.assertLogs(level="INFO") as logs,
        ):
            BRIDGE.main()

        factory.assert_called_once_with(
            "COM7", do_not_open=True, exclusive=True, timeout=0.2, write_timeout=0
        )
        create_socket.assert_called_once_with(BRIDGE.socket.AF_INET, BRIDGE.socket.SOCK_STREAM)
        server_socket.bind.assert_called_once_with(("", 22217))
        self.assertEqual(server_socket.listen.call_count, 1)
        server_socket.close.assert_called_once_with()
        self.assertEqual(closed_sessions, clients[1:])
        self.assertEqual(
            [call.args[:2] for call in redirector.call_args_list],
            [(serial_port, clients[1]), (serial_port, clients[2])],
        )
        self.assertEqual(redirector.return_value.shortcircuit.call_count, 2)
        hostname.assert_not_called()
        host_address.assert_not_called()
        self.assertNotIn(f"rfc2217://{virtual_ip}", output.getvalue() + "\n".join(logs.output))
        warnings = [record for record in logs.records if record.levelno >= logging.WARNING]
        self.assertEqual([record.levelno for record in warnings], [logging.WARNING])
        self.assertIn(str(failure), warnings[0].getMessage())

    def test_serial_failure_wakes_recv_without_a_second_warning(self):
        for operation in ("in_waiting", "read"):
            with self.subTest(operation=operation):
                recv_started = threading.Event()
                recv_released = threading.Event()
                serial_port = mock.Mock(baudrate=115200, bytesize=8, parity="N", stopbits=1)
                serial_port.in_waiting = 0
                client_socket = mock.Mock()
                failure = BRIDGE.serial.SerialException(
                    "ClearCommError failed (PermissionError(13, 'Access is denied.', None, 22))"
                )
                socket_shutdown = OSError(10058, "Cannot send after socket shutdown", None, 10058)
                socket_shutdown.winerror = 10058

                def fail_serial(*_args):
                    self.assertTrue(recv_started.wait(timeout=2), "TCP writer did not enter recv")
                    raise failure

                def recv(_size):
                    recv_started.set()
                    self.assertTrue(recv_released.wait(timeout=2), "Serial failure did not wake recv")
                    raise socket_shutdown

                if operation == "in_waiting":
                    type(serial_port).in_waiting = mock.PropertyMock(side_effect=fail_serial)
                else:
                    serial_port.read.side_effect = fail_serial
                client_socket.recv.side_effect = recv
                client_socket.shutdown.side_effect = lambda _how: recv_released.set()
                redirector = BRIDGE.UsbSerialJtagRedirector(serial_port, client_socket)

                with self.assertLogs(level="DEBUG") as logs:
                    redirector.shortcircuit()

                warnings = [record for record in logs.records if record.levelno >= logging.WARNING]
                self.assertEqual([record.levelno for record in warnings], [logging.WARNING])
                self.assertIn(str(failure), warnings[0].getMessage())
                self.assertNotIn(str(socket_shutdown), "\n".join(logs.output))
                client_socket.shutdown.assert_any_call(BRIDGE.socket.SHUT_RDWR)
                if operation == "in_waiting":
                    serial_port.read.assert_not_called()
                else:
                    serial_port.read.assert_called_once_with(1)

    def test_client_eof_shuts_down_tcp_and_joins_reader_quietly(self):
        read_started = threading.Event()
        read_released = threading.Event()
        reader_threads = []
        serial_port = mock.Mock(baudrate=115200, bytesize=8, parity="N", stopbits=1, in_waiting=4)
        client_socket = mock.Mock()

        def read(_size):
            reader_threads.append(threading.current_thread())
            read_started.set()
            if not read_released.wait(timeout=2):
                raise AssertionError("TCP shutdown did not release the mock serial read")
            return b""

        def recv(_size):
            self.assertTrue(read_started.wait(timeout=2), "Reader did not enter serial read")
            return b""

        def shutdown(_how):
            read_released.set()
            raise OSError("socket already closed")

        serial_port.read.side_effect = read
        client_socket.recv.side_effect = recv
        client_socket.shutdown.side_effect = shutdown
        redirector = BRIDGE.UsbSerialJtagRedirector(serial_port, client_socket)

        with (
            mock.patch.object(
                threading.Thread, "join", autospec=True, side_effect=threading.Thread.join
            ) as join,
            self.assertNoLogs(level="DEBUG"),
        ):
            redirector.shortcircuit()

        client_socket.shutdown.assert_any_call(BRIDGE.socket.SHUT_RDWR)
        serial_port.read.assert_called_once_with(4)
        serial_port.write.assert_not_called()
        self.assertIn(reader_threads[0], [call.args[0] for call in join.call_args_list])
        self.assertFalse(reader_threads[0].is_alive())


if __name__ == "__main__":
    unittest.main()
