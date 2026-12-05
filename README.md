# zAuro Low Latency macOS room-transition lab

This file-only comparison measures stereo Music center at 48 kHz with 256-frame host buffers. It validates the 959-frame direct path and compares the rear pair after bidirectional room switches in 7.1.4 and Auro 13.1. The stock engine, filters and music fixtures are supplied separately. No audio device is opened.

Manual GitHub Actions runs build a universal VST3 and exercise it under native Apple Silicon, Rosetta and native Intel on standard runners. Outputs are numerical measurements. A successful workflow indicates that measurement completed. Release approval depends on the measured latency, center output and transition results.

