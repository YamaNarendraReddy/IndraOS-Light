#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 Yama Narendra Reddy
# Block service actions during package configuration (first-boot second stage).
# IndraOS-Light starts services explicitly from /etc/init.d/rcS, never via invoke-rc.d.
exit 101
