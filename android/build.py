"""Build the unsigned receiver APK using JDK 17+, Android platform 35 and Build Tools 35.0.0."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import zipfile

root = Path(__file__).resolve().parent
sdk = Path(os.environ.get("ANDROID_HOME", "."))
tools = Path(os.environ.get("APC_BUILD_TOOLS", sdk / "build-tools" / "35.0.0"))
platform = Path(os.environ.get("APC_ANDROID_JAR", sdk / "platforms" / "android-35" / "android.jar"))
java = Path(os.environ["JAVA_HOME"]) / "bin"
exe = ".exe" if os.name == "nt" else ""
out = root / "build"
out.mkdir(exist_ok=True)

def run(*args):
    subprocess.run([str(x) for x in args], check=True)

with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    classes = work / "classes"
    classes.mkdir()
    run(java / ("javac" + exe), "-encoding", "UTF-8", "-source", "8", "-target", "8",
        "-bootclasspath", str(platform) + os.pathsep + str(tools / "core-lambda-stubs.jar"),
        "-d", classes, *sorted((root / "src").rglob("*.java")))
    jar = shutil.make_archive(str(work / "classes"), "zip", classes)
    Path(jar).rename(work / "classes.jar")
    run(java / ("java" + exe), "-cp", tools / "lib" / "d8.jar", "com.android.tools.r8.D8",
        "--min-api", "26", "--lib", platform, "--output", work, work / "classes.jar")
    apk = work / "base.apk"
    compiled = work / "res.zip"
    run(tools / ("aapt2" + exe), "compile", "--dir", root / "res", "-o", compiled)
    run(tools / ("aapt2" + exe), "link", compiled, "-I", platform, "--manifest", root / "AndroidManifest.xml", "-o", apk)
    with zipfile.ZipFile(apk, "a", compression=zipfile.ZIP_DEFLATED) as package:
        package.write(work / "classes.dex", "classes.dex")
    run(tools / ("zipalign" + exe), "-f", "4", apk, out / "BlueDuplex-unsigned.apk")
print(out / "BlueDuplex-unsigned.apk")
