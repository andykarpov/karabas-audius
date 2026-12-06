"""Portable release entry point; no hardware access."""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from build_bus_diag import main

if __name__ == '__main__':
    if '--mode' not in sys.argv:
        sys.argv.extend(('--mode', 'release'))
    main()
