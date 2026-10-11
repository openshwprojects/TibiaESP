#!/usr/bin/env python3
"""Regression tests for the Tibia 7.7 login-address slot matcher."""

import unittest

import patch_client_ip


class LoginAddressSlotTests(unittest.TestCase):
    def test_matches_every_supported_login_endpoint_form(self):
        values = (
            b"tibia1.cipsoft.com",
            b"tibia12.cipsoft.com",
            b"server.tibia.com",
            b"login01.tibia.com",
            b"192.168.0.213",
        )
        data = b"prefix\0" + b"\0".join(values) + b"\0suffix"
        slots = patch_client_ip.find_slots(data)
        self.assertEqual([data[offset:offset + length] for offset, length in slots],
                         list(values))

    def test_does_not_treat_web_host_as_login_endpoint(self):
        data = b"www.tibia.com\0account.tibia.com\0"
        self.assertEqual(patch_client_ip.find_slots(data), [])

    def test_explicit_from_matches_only_exact_nul_terminated_value(self):
        data = b"server.tibia.com\0xserver.tibia.com\0server.tibia.com.br\0"
        slots = patch_client_ip.find_slots(data, "server.tibia.com")
        self.assertEqual(slots, [(0, len("server.tibia.com"))])


if __name__ == "__main__":
    unittest.main()
