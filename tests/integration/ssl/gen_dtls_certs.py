import datetime
import os
import shutil

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec, rsa
from cryptography.x509.oid import ExtendedKeyUsageOID, NameOID

OUT = os.path.join(".tmp", "dtls-certs")
FIXTURES = os.path.join("tests", "resource", "crypto", "ecc-dtls")
os.makedirs(OUT, exist_ok=True)
os.makedirs(FIXTURES, exist_ok=True)

now = datetime.datetime.now(datetime.timezone.utc)


def name(cn):
    return x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, cn)])


def write_key(filename, key):
    data = key.private_bytes(serialization.Encoding.PEM,
                             serialization.PrivateFormat.PKCS8,
                             serialization.NoEncryption())
    with open(os.path.join(OUT, filename), "wb") as handle:
        handle.write(data)


def write_cert(filename, cert):
    with open(os.path.join(OUT, filename), "wb") as handle:
        handle.write(cert.public_bytes(serialization.Encoding.PEM))


def issue(subject_cn, key, issuer_cert, issuer_key, is_ca, eku, san_dns=None):
    builder = x509.CertificateBuilder()
    builder = builder.subject_name(name(subject_cn))
    builder = builder.issuer_name(issuer_cert.subject if issuer_cert else name(subject_cn))
    builder = builder.public_key(key.public_key())
    builder = builder.serial_number(x509.random_serial_number())
    builder = builder.not_valid_before(now - datetime.timedelta(days=1))
    builder = builder.not_valid_after(now + datetime.timedelta(days=3650))
    builder = builder.add_extension(x509.BasicConstraints(ca=is_ca, path_length=None), critical=True)
    builder = builder.add_extension(
        x509.KeyUsage(digital_signature=True, content_commitment=False, key_encipherment=not is_ca,
                      data_encipherment=False, key_agreement=False, key_cert_sign=is_ca,
                      crl_sign=is_ca, encipher_only=False, decipher_only=False), critical=True)
    if eku is not None:
        builder = builder.add_extension(x509.ExtendedKeyUsage([eku]), critical=False)
    if san_dns:
        builder = builder.add_extension(
            x509.SubjectAlternativeName([x509.DNSName("localhost"), x509.IPAddress(__import__("ipaddress").ip_address("127.0.0.1"))]),
            critical=False)
    return builder.sign(issuer_key, hashes.SHA256())


ca_key = ec.generate_private_key(ec.SECP256R1())
ca_cert = issue("NeForce DTLS Test CA", ca_key, None, ca_key, True, None)

fixtures = {}
for label, key, eku, san in [
    ("server-ec", ec.generate_private_key(ec.SECP256R1()), ExtendedKeyUsageOID.SERVER_AUTH, True),
    ("server-ec384", ec.generate_private_key(ec.SECP384R1()), ExtendedKeyUsageOID.SERVER_AUTH, True),
    ("server-rsa", rsa.generate_private_key(public_exponent=65537, key_size=2048), ExtendedKeyUsageOID.SERVER_AUTH, True),
    ("client-rsa", rsa.generate_private_key(public_exponent=65537, key_size=2048), ExtendedKeyUsageOID.CLIENT_AUTH, False),
    ("client-ec", ec.generate_private_key(ec.SECP256R1()), ExtendedKeyUsageOID.CLIENT_AUTH, False),
]:
    cert = issue(label + ".localhost", key, ca_cert, ca_key, False, eku, san)
    write_key(label + ".key", key)
    write_cert(label + ".crt", cert)
    fixtures[label] = (cert, key)

write_key("ca.key", ca_key)
write_cert("ca.crt", ca_cert)

for filename in os.listdir(OUT):
    shutil.copyfile(os.path.join(OUT, filename), os.path.join(FIXTURES, filename))

print("generated", len(os.listdir(OUT)), "files into", OUT, "and", FIXTURES)
