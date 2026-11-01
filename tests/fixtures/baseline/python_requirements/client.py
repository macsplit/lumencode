import requests.sessions
from rich.console import Console
import dev_helper
import direct_package


def fetch():
    return requests.sessions.Session(), Console(), dev_helper, direct_package
