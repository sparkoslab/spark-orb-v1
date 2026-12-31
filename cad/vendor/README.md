# Vendor model (not included)

The scripts check the base against the display board's own 3D model.

1. Open the Waveshare wiki page for **ESP32-S3-Touch-AMOLED-1.75**.
2. Under Resources, download the 3D drawing (a STEP file).
3. Save it here as `ESP32-S3-Touch-AMOLED-1_75.stp`.

Without it, `cad/src/glass_orb_v1_1.py --no-step` still builds every printed part. Only the board picture and the board checks are skipped.
