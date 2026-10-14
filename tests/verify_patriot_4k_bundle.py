"""Read-only verification of the frozen preparation bundle; never extracts it."""
import argparse,hashlib,json,pathlib,tarfile
p=argparse.ArgumentParser();p.add_argument('--directory',required=True);p.add_argument('--source-root');a=p.parse_args()
directory=pathlib.Path(a.directory)
expected_archive='e09fd420211c8c89f12b933e7b4db3c5900a231faa3ca07848c7f2057d0822af'
expected_images={'candidate':'b3d388ba36b4d44e4f585e467fb67ebf40b0816f8e6577f62df269cc3832afe2','verifier':'0b2c9a08c5b8d7606be93b871558b8f16bd4a506a3b293e15d18cdedaaa7bd6a'}
def sha_stream(stream):
    h=hashlib.sha256()
    for data in iter(lambda:stream.read(1048576),b''):h.update(data)
    return h.hexdigest()
def sha(path):
    with path.open('rb') as f:return sha_stream(f)
archive=directory/'seyrix-phase7d-4k-preparation.tar.gz'
assert sha(archive)==expected_archive,'Original archive changed'
assert (directory/'bundle.sha256').read_text().strip()==expected_archive+'  '+archive.name
checks={line.split('  ',1)[1]:line.split('  ',1)[0] for line in (directory/'SHA256SUMS').read_text().splitlines()}
verified=set();production_files=0;normalized_powershell_files=0
prefix='seyrix-phase7d-4k-preparation/'
with tarfile.open(archive,'r:gz') as t:
    for member in t:
        if member.isdir():continue
        assert member.isfile() and member.name.startswith(prefix),'Unexpected archive member'
        relative=member.name[len(prefix):]
        assert '..' not in pathlib.PurePosixPath(relative).parts
        stream=t.extractfile(member)
        if relative=='SHA256SUMS':
            assert stream.read()==(directory/'SHA256SUMS').read_bytes();continue
        assert relative not in verified and relative in checks
        digest=sha_stream(stream);assert digest==checks[relative],relative;verified.add(relative)
        for mode,wanted in expected_images.items():
            if relative==mode+'/seyrix-usb.img':assert digest==wanted
        if a.source_root and (relative.startswith('source/kernel/') or relative=='source/scripts/Build.ps1'):
            source=pathlib.Path(a.source_root)/relative[len('source/'):]
            current=sha(source)
            if current!=digest and source.suffix=='.ps1':
                # Git enforces CRLF checkout for PowerShell; frozen snapshot is LF.
                current=hashlib.sha256(source.read_bytes().replace(b'\r\n',b'\n')).hexdigest()
                normalized_powershell_files+=1
            assert current==digest,'Compiled production source changed: '+str(source)
            production_files+=1
assert verified==set(checks) and len(verified)==734
print(json.dumps({'result':'PASS','archiveSha256':expected_archive,'verifiedBundledFiles':len(verified),'currentProductionFilesMatched':production_files,'powerShellLineEndingsNormalized':normalized_powershell_files,'imageSha256':expected_images,'physicalExecutionAuthorized':False},indent=2))
