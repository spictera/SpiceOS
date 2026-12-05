#!/usr/bin/env python3
"""Create missing desktop drawers without replacing an existing disk."""
import sys
from install_workbench import install_entries
install_entries(sys.argv[1],[(name,None) for name in ['SYS','SYS/Prefs','ENVARC','ENVARC/sys','docs']])
