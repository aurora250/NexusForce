#!/usr/bin/env python3
"""Generate X.509 chain, CRL and OCSP fixtures with OpenSSL-backed cryptography."""

import datetime
import ipaddress
from pathlib import Path

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec, ed25519, padding, rsa
from cryptography.x509 import ocsp
from cryptography.x509.oid import ExtendedKeyUsageOID, NameOID

ROOT = Path(__file__).resolve().parent.parent
BASE = ROOT / 'x509'
CERTS = BASE / 'certs'
CRLS = BASE / 'crl'
OCSPS = BASE / 'ocsp'
for directory in (CERTS, CRLS, OCSPS):
    directory.mkdir(parents=True, exist_ok=True)

PAST = datetime.datetime(2020, 1, 1, tzinfo=datetime.timezone.utc)
FUTURE = datetime.datetime(2035, 1, 1, tzinfo=datetime.timezone.utc)
EXPIRED = datetime.datetime(2021, 1, 1, tzinfo=datetime.timezone.utc)
FUTURE_START = datetime.datetime(2030, 1, 1, tzinfo=datetime.timezone.utc)


def name(common_name: str, organization: str = 'NeForce Test') -> x509.Name:
    return x509.Name([x509.NameAttribute(NameOID.ORGANIZATION_NAME, organization),
                      x509.NameAttribute(NameOID.COMMON_NAME, common_name)])


def key_usage(ca: bool, cert_sign: bool = None):
    if cert_sign is None:
        cert_sign = ca
    return x509.KeyUsage(digital_signature=True, content_commitment=False, key_encipherment=not ca,
                         data_encipherment=False, key_agreement=False, key_cert_sign=cert_sign,
                         crl_sign=cert_sign, encipher_only=False, decipher_only=False)


def make_cert(subject, issuer_subject, public_key, signing_key, *,
              ca=False, path_length=None, add_basic_constraints=True, add_key_usage=True,
              cert_sign=None, eku=None, san=None, name_constraints=None, extra_extensions=(),
              not_before=PAST, not_after=FUTURE, serial=None, algorithm=hashes.SHA256(),
              rsa_padding=None):
    builder = x509.CertificateBuilder()
    builder = builder.subject_name(subject)
    builder = builder.issuer_name(issuer_subject)
    builder = builder.public_key(public_key)
    builder = builder.serial_number(serial if serial is not None else x509.random_serial_number())
    builder = builder.not_valid_before(not_before)
    builder = builder.not_valid_after(not_after)
    if add_basic_constraints:
        builder = builder.add_extension(x509.BasicConstraints(ca=ca, path_length=path_length), critical=True)
    if add_key_usage:
        builder = builder.add_extension(key_usage(ca, cert_sign), critical=True)
    if eku is not None:
        builder = builder.add_extension(x509.ExtendedKeyUsage(eku), critical=False)
    if san is not None:
        builder = builder.add_extension(san, critical=False)
    if name_constraints is not None:
        builder = builder.add_extension(name_constraints, critical=True)
    for extension, critical in extra_extensions:
        builder = builder.add_extension(extension, critical=critical)
    return builder.sign(signing_key, algorithm, rsa_padding=rsa_padding)


def self_signed(subject, key, **kwargs):
    algorithm = kwargs.pop('algorithm', hashes.SHA256())
    rsa_padding = kwargs.pop('rsa_padding', None)
    public = key.public_key() if hasattr(key, 'public_key') else key
    return make_cert(subject, subject, public, key, algorithm=algorithm, rsa_padding=rsa_padding, **kwargs)


def save(directory: Path, name_value: str, der: bytes):
    (directory / (name_value + '.der')).write_bytes(der)


def build():
    roots = {}
    inter = {}
    leaves = {}
    root_key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    root = self_signed(name('NeForce Root CA'), root_key, ca=True, cert_sign=True)
    save(CERTS, 'root_rsa', root.public_bytes(serialization.Encoding.DER))
    roots['root_rsa'] = (root, root_key)
    root384_key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    root384 = self_signed(name('NeForce Root SHA384 CA'), root384_key, ca=True, algorithm=hashes.SHA384())
    save(CERTS, 'root_sha384', root384.public_bytes(serialization.Encoding.DER))
    roots['root_sha384'] = (root384, root384_key)
    root_pss_key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    root_pss = self_signed(name('NeForce Root PSS CA'), root_pss_key, ca=True,
                           rsa_padding=padding.PSS(mgf=padding.MGF1(hashes.SHA256()), salt_length=32))
    save(CERTS, 'root_pss', root_pss.public_bytes(serialization.Encoding.DER))
    roots['root_pss'] = (root_pss, root_pss_key)
    root_ec_key = ec.generate_private_key(ec.SECP256R1())
    root_ec = self_signed(name('NeForce Root EC CA'), root_ec_key, ca=True, algorithm=hashes.SHA256())
    save(CERTS, 'root_ec', root_ec.public_bytes(serialization.Encoding.DER))
    roots['root_ec'] = (root_ec, root_ec_key)
    root_ed_key = ed25519.Ed25519PrivateKey.generate()
    root_ed = self_signed(name('NeForce Root Ed25519 CA'), root_ed_key, ca=True, algorithm=None)
    save(CERTS, 'root_ed25519', root_ed.public_bytes(serialization.Encoding.DER))
    roots['root_ed25519'] = (root_ed, root_ed_key)
    root_expired_key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    root_expired = self_signed(name('NeForce Expired Root CA'), root_expired_key, ca=True, not_after=EXPIRED)
    save(CERTS, 'root_expired', root_expired.public_bytes(serialization.Encoding.DER))
    roots['root_expired'] = (root_expired, root_expired_key)
    untrusted_key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    untrusted = self_signed(name('Other Root CA'), untrusted_key, ca=True)
    save(CERTS, 'root_untrusted', untrusted.public_bytes(serialization.Encoding.DER))
    roots['root_untrusted'] = (untrusted, untrusted_key)

    inter_key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    inter_a = make_cert(name('NeForce Intermediate CA'), root.subject, inter_key.public_key(), root_key, ca=True)
    save(CERTS, 'inter_a', inter_a.public_bytes(serialization.Encoding.DER))
    inter['inter_a'] = (inter_a, inter_key)
    pl0_key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    inter_pl0 = make_cert(name('NeForce PathLen0 CA'), root.subject, pl0_key.public_key(), root_key,
                          ca=True, path_length=0)
    save(CERTS, 'inter_pl0', inter_pl0.public_bytes(serialization.Encoding.DER))
    inter['inter_pl0'] = (inter_pl0, pl0_key)
    subca_key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    subca = make_cert(name('NeForce Sub CA'), inter_pl0.subject, subca_key.public_key(), pl0_key, ca=True)
    save(CERTS, 'subca_pl0', subca.public_bytes(serialization.Encoding.DER))
    inter['subca_pl0'] = (subca, subca_key)
    nobc_key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    inter_nobc = make_cert(name('NeForce Non-CA Issuer'), root.subject, nobc_key.public_key(), root_key,
                           ca=False, add_key_usage=False)
    save(CERTS, 'inter_nobc', inter_nobc.public_bytes(serialization.Encoding.DER))
    inter['inter_nobc'] = (inter_nobc, nobc_key)
    badku_key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    inter_badku = make_cert(name('NeForce Bad KU CA'), root.subject, badku_key.public_key(), root_key,
                            ca=True, cert_sign=False)
    save(CERTS, 'inter_badku', inter_badku.public_bytes(serialization.Encoding.DER))
    inter['inter_badku'] = (inter_badku, badku_key)
    nokey_usage_key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    inter_nokey = make_cert(name('NeForce No KU CA'), root.subject, nokey_usage_key.public_key(), root_key,
                            ca=True, add_key_usage=False)
    save(CERTS, 'inter_nokeyusage', inter_nokey.public_bytes(serialization.Encoding.DER))
    inter['inter_nokeyusage'] = (inter_nokey, nokey_usage_key)
    eku_key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    inter_eku = make_cert(name('NeForce Server EKU CA'), root.subject, eku_key.public_key(), root_key,
                          ca=True, eku=[ExtendedKeyUsageOID.SERVER_AUTH])
    save(CERTS, 'inter_eku_server', inter_eku.public_bytes(serialization.Encoding.DER))
    inter['inter_eku_server'] = (inter_eku, eku_key)
    nc_key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    nc = x509.NameConstraints(permitted_subtrees=[x509.DNSName('.example.com')],
                              excluded_subtrees=[x509.DNSName('bad.example.com')])
    inter_nc = make_cert(name('NeForce NC CA'), root.subject, nc_key.public_key(), root_key,
                         ca=True, name_constraints=nc)
    save(CERTS, 'inter_nc', inter_nc.public_bytes(serialization.Encoding.DER))
    inter['inter_nc'] = (inter_nc, nc_key)

    leaf_key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    leaf_public = leaf_key.public_key()
    def leaf(name_value, issuer_cert, issuer_key, **kwargs):
        cert = make_cert(name(name_value), issuer_cert.subject, leaf_public, issuer_key, ca=False,
                         key_usage_value=None) if False else make_cert(
            name(name_value), issuer_cert.subject, leaf_public, issuer_key, ca=False, **kwargs)
        save(CERTS, name_value, cert.public_bytes(serialization.Encoding.DER))
        leaves[name_value] = cert
    san_main = x509.SubjectAlternativeName([x509.DNSName('www.example.com'), x509.DNSName('example.com')])
    leaf('leaf_ok', inter_a, inter_key, san=san_main, eku=[ExtendedKeyUsageOID.SERVER_AUTH])
    leaf('leaf_cn_only', inter_a, inter_key)
    leaf('leaf_wildcard', inter_a, inter_key, san=x509.SubjectAlternativeName([x509.DNSName('*.example.com')]))
    leaf('leaf_wildcard_deep', inter_a, inter_key,
         san=x509.SubjectAlternativeName([x509.DNSName('*.sub.example.com')]))
    leaf('leaf_ip', inter_a, inter_key,
         san=x509.SubjectAlternativeName([x509.IPAddress(ipaddress.ip_address('192.0.2.1')),
                                          x509.IPAddress(ipaddress.ip_address('2001:db8::1'))]))
    leaf('leaf_email', inter_a, inter_key,
         san=x509.SubjectAlternativeName([x509.RFC822Name('alice@example.com')]))
    leaf('leaf_uri', inter_a, inter_key,
         san=x509.SubjectAlternativeName([x509.UniformResourceIdentifier('https://example.com/a')]))
    leaf('leaf_eku_client', inter_a, inter_key, eku=[ExtendedKeyUsageOID.CLIENT_AUTH])
    leaf('leaf_eku_any', inter_a, inter_key, eku=[ExtendedKeyUsageOID.ANY_EXTENDED_KEY_USAGE])
    leaf('leaf_eku_both', inter_a, inter_key,
         eku=[ExtendedKeyUsageOID.SERVER_AUTH, ExtendedKeyUsageOID.CLIENT_AUTH])
    leaf('leaf_unknown_critical', inter_a, inter_key,
         extra_extensions=[(x509.UnrecognizedExtension(x509.ObjectIdentifier('1.3.6.1.4.1.99999.1'), b'\x05\x00'), True)])
    leaf('leaf_expired', inter_a, inter_key, not_after=EXPIRED)
    leaf('leaf_notyet', inter_a, inter_key, not_before=FUTURE_START)
    leaf('leaf_nc_ok', inter_nc, nc_key, san=x509.SubjectAlternativeName([x509.DNSName('www.example.com')]))
    leaf('leaf_nc_violation', inter_nc, nc_key, san=x509.SubjectAlternativeName([x509.DNSName('evil.com')]))
    leaf('leaf_nc_excluded', inter_nc, nc_key,
         san=x509.SubjectAlternativeName([x509.DNSName('bad.example.com')]))
    cn_nc_key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    cn_nc = make_cert(name('www.example.com'), inter_nc.subject, cn_nc_key.public_key(), nc_key, ca=False)
    save(CERTS, 'leaf_cn_under_nc', cn_nc.public_bytes(serialization.Encoding.DER))
    leaf('leaf_badku', inter_badku, badku_key)
    leaf('leaf_nobc', inter_nobc, nobc_key)
    leaf('leaf_subca', subca, subca_key)
    leaf('leaf_eku_ca', inter_eku, eku_key)
    leaf('leaf_nokeyusage', inter_nokey, nokey_usage_key)
    leaf('leaf_pss_signed', root_pss, root_pss_key,
         algorithm=hashes.SHA256(), rsa_padding=padding.PSS(mgf=padding.MGF1(hashes.SHA256()), salt_length=32),
         not_before=PAST)
    # Forged: issuer name of inter_a, but signed by an unrelated key.
    forged_key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    forged = make_cert(name('leaf_forged'), inter_a.subject, leaf_public, forged_key, ca=False)
    save(CERTS, 'leaf_forged', forged.public_bytes(serialization.Encoding.DER))
    # EC and Ed25519 leaves.
    ec_leaf_key = ec.generate_private_key(ec.SECP256R1())
    ec_leaf = make_cert(name('leaf_ec'), root_ec.subject, ec_leaf_key.public_key(), root_ec_key, ca=False,
                        algorithm=hashes.SHA256())
    save(CERTS, 'leaf_ec', ec_leaf.public_bytes(serialization.Encoding.DER))
    ed_leaf_key = ed25519.Ed25519PrivateKey.generate()
    ed_leaf = make_cert(name('leaf_ed25519'), root_ed.subject, ed_leaf_key.public_key(), root_ed_key,
                        ca=False, algorithm=None)
    save(CERTS, 'leaf_ed25519', ed_leaf.public_bytes(serialization.Encoding.DER))
    # Self-signed leaf used as an explicit trust anchor.
    anchor_key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    anchor = self_signed(name('Self Signed Leaf'), anchor_key, ca=False, cert_sign=False)
    save(CERTS, 'leaf_selfsigned', anchor.public_bytes(serialization.Encoding.DER))
    # Leaf under the expired root.
    expired_leaf_key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    expired_leaf = make_cert(name('leaf_expired_root'), root_expired.subject,
                             expired_leaf_key.public_key(), root_expired_key, ca=False)
    save(CERTS, 'leaf_expired_root', expired_leaf.public_bytes(serialization.Encoding.DER))
    return {'root': root, 'root_key': root_key, 'inter_a': inter_a, 'inter_key': inter_key,
            'leaf_ok': leaves['leaf_ok'], 'leaf_subca': leaves['leaf_subca'],
            'subca': subca, 'inter_pl0': inter_pl0, 'root_pss': root_pss, 'root_pss_key': root_pss_key,
            'root_ec': root_ec, 'root_ec_key': root_ec_key,
            'root_expired': root_expired, 'root_expired_key': root_expired_key,
            'root_untrusted': untrusted, 'root_untrusted_key': untrusted_key}


def cert_rows(keys):
    rows = []
    order = sorted(path.stem for path in CERTS.glob('*.der'))
    for stem in order:
        der = (CERTS / (stem + '.der')).read_bytes()
        cert = x509.load_der_x509_certificate(der)
        is_ca = False
        path_length = -1
        try:
            bc = cert.extensions.get_extension_for_class(x509.BasicConstraints).value
            is_ca = bc.ca
            path_length = bc.path_length if bc.path_length is not None else -1
        except x509.ExtensionNotFound:
            pass
        key_cert_sign = 0
        try:
            ku = cert.extensions.get_extension_for_class(x509.KeyUsage).value
            key_cert_sign = 1 if ku.key_cert_sign else 0
        except x509.ExtensionNotFound:
            pass
        has_san = 0
        dns = ''
        ips = ''
        emails = ''
        uris = ''
        try:
            san = cert.extensions.get_extension_for_class(x509.SubjectAlternativeName).value
            has_san = 1
            dns = ','.join(san.get_values_for_type(x509.DNSName))
            ips = ','.join(str(value) for value in san.get_values_for_type(x509.IPAddress))
            emails = ','.join(san.get_values_for_type(x509.RFC822Name))
            uris = ','.join(san.get_values_for_type(x509.UniformResourceIdentifier))
        except x509.ExtensionNotFound:
            pass
        has_eku = 0
        permits_server = 1
        permits_client = 1
        try:
            eku = cert.extensions.get_extension_for_class(x509.ExtendedKeyUsage).value
            has_eku = 1
            oids = [oid.dotted_string for oid in eku]
            permits_server = 1 if ('1.3.6.1.5.5.7.3.1' in oids or '2.5.29.37.0' in oids) else 0
            permits_client = 1 if ('1.3.6.1.5.5.7.3.2' in oids or '2.5.29.37.0' in oids) else 0
        except x509.ExtensionNotFound:
            pass
        has_nc = 0
        try:
            cert.extensions.get_extension_for_class(x509.NameConstraints)
            has_nc = 1
        except x509.ExtensionNotFound:
            pass
        unknown_critical = 0
        try:
            for extension in cert.extensions:
                if extension.critical and extension.oid.dotted_string == '1.3.6.1.4.1.99999.1':
                    unknown_critical = 1
        except Exception:
            pass
        cn = ''
        for attribute in cert.subject.get_attributes_for_oid(NameOID.COMMON_NAME):
            cn = attribute.value
        rows.append('|'.join([stem, str(cert.version.value), f'{cert.serial_number:x}',
                              '1' if is_ca else '0', '1' if path_length >= 0 else '0', str(path_length),
                              str(key_cert_sign), str(has_san), dns, ips, emails, uris,
                              str(has_eku), str(permits_server), str(permits_client), str(has_nc),
                              str(unknown_critical), cn]))
    (BASE / 'certs.tsv').write_text(
        '# name|version|serial|is_ca|has_path_len|path_len|key_cert_sign|has_san|dns|ips|emails|uris|'
        'has_eku|permits_server|permits_client|has_nc|unknown_critical|cn\n'
        + '\n'.join(rows) + '\n', encoding='ascii')
    return rows


def mutation_rows():
    rows = []
    for stem in ['root_rsa', 'inter_a', 'leaf_ok', 'leaf_ec', 'root_ed25519']:
        der = bytearray((CERTS / (stem + '.der')).read_bytes())
        for cut in [1, 2, 5, len(der) // 3, len(der) // 2, len(der) - 1]:
            rows.append('|'.join([stem + '-truncated', bytes(der[:cut]).hex(), '0']))
        for offset, label in [(0, 'tag'), (1, 'outer-length'), (2, 'version-tag')]:
            mutated = bytearray(der)
            mutated[offset] ^= 0x01
            rows.append('|'.join([stem + '-' + label, bytes(mutated).hex(), '0']))
        rows.append('|'.join([stem + '-trailing', (bytes(der) + b'\x00').hex(), '0']))
        rows.append('|'.join([stem + '-duplicate', (bytes(der) + bytes(der)).hex(), '0']))
        # Flipping a signature byte leaves the structure valid but breaks the signature.
        mutated = bytearray(der)
        mutated[-1] ^= 0x80
        rows.append('|'.join([stem + '-signature', bytes(mutated).hex(), '1']))
    return rows


def chain_rows():
    rows = []
    def add(case, root, inter_name, leaf_name, hostname, max_depth, purpose, crls, ocsps, mode, error):
        rows.append('|'.join([case, root, inter_name, leaf_name, hostname, str(max_depth), purpose,
                              crls, ocsps, mode, str(error)]))
    add('ok', 'root_rsa', 'inter_a', 'leaf_ok', 'www.example.com', 8, 'server', '', '', 'best', 0)
    add('ok_example_com', 'root_rsa', 'inter_a', 'leaf_ok', 'example.com', 8, 'server', '', '', 'best', 0)
    add('hostname_mismatch', 'root_rsa', 'inter_a', 'leaf_ok', 'other.example.com', 8, 'server', '', '', 'best', 6)
    add('wildcard_ok', 'root_rsa', 'inter_a', 'leaf_wildcard', 'a.example.com', 8, 'server', '', '', 'best', 0)
    add('wildcard_multi_label', 'root_rsa', 'inter_a', 'leaf_wildcard', 'a.b.example.com', 8, 'server', '', '',
        'best', 6)
    add('wildcard_deep_ok', 'root_rsa', 'inter_a', 'leaf_wildcard_deep', 'a.sub.example.com', 8, 'server', '', '',
        'best', 0)
    add('wildcard_deep_too_deep', 'root_rsa', 'inter_a', 'leaf_wildcard_deep', 'a.b.sub.example.com', 8,'server',
        '', '', 'best', 6)
    add('ip_v4', 'root_rsa', 'inter_a', 'leaf_ip', '192.0.2.1', 8, 'any', '', '', 'best', 0)
    add('ip_v6', 'root_rsa', 'inter_a', 'leaf_ip', '2001:db8::1', 8, 'any', '', '', 'best', 0)
    add('ip_wrong', 'root_rsa', 'inter_a', 'leaf_ip', '192.0.2.2', 8, 'any', '', '', 'best', 6)
    add('cn_only_rejected', 'root_rsa', 'inter_a', 'leaf_cn_only', 'leaf_cn_only', 8, 'any', '', '', 'best', 6)
    add('email_no_hostname', 'root_rsa', 'inter_a', 'leaf_email', '', 8, 'any', '', '', 'best', 0)
    add('uri_no_hostname', 'root_rsa', 'inter_a', 'leaf_uri', '', 8, 'any', '', '', 'best', 0)
    add('expired_leaf', 'root_rsa', 'inter_a', 'leaf_expired', '', 8, 'any', '', '', 'best', 1)
    add('not_yet_valid', 'root_rsa', 'inter_a', 'leaf_notyet', '', 8, 'any', '', '', 'best', 2)
    add('untrusted_root', 'root_untrusted', 'inter_a', 'leaf_ok', '', 8, 'any', '', '', 'best', 3)
    add('forged_signature', 'root_rsa', 'inter_a', 'leaf_forged', '', 8, 'any', '', '', 'best', 4)
    add('missing_intermediate', 'root_rsa', '', 'leaf_ok', '', 8, 'any', '', '', 'best', 3)
    add('max_depth_zero', 'root_rsa', 'inter_a', 'leaf_ok', '', 0, 'any', '', '', 'best', 5)
    add('pathlen_violation', 'root_rsa', 'subca_pl0,inter_pl0', 'leaf_subca', '', 8, 'any', '', '', 'best', 5)
    add('missing_basic_constraints', 'root_rsa', 'inter_nobc', 'leaf_nobc', '', 8, 'any', '', '', 'best', 7)
    add('bad_key_usage', 'root_rsa', 'inter_badku', 'leaf_badku', '', 8, 'any', '', '', 'best', 5)
    add('no_key_usage_ok', 'root_rsa', 'inter_nokeyusage', 'leaf_nokeyusage', '', 8, 'any', '', '', 'best', 0)
    add('unknown_critical', 'root_rsa', 'inter_a', 'leaf_unknown_critical', '', 8, 'any', '', '', 'best', 5)
    add('name_constraints_ok', 'root_rsa', 'inter_nc', 'leaf_nc_ok', 'www.example.com', 8, 'any', '', '', 'best', 0)
    add('name_constraints_violation', 'root_rsa', 'inter_nc', 'leaf_nc_violation', '', 8, 'any', '', '', 'best',
        5)
    add('name_constraints_excluded', 'root_rsa', 'inter_nc', 'leaf_nc_excluded', '', 8, 'any', '', '', 'best', 5)
    add('eku_server_ok', 'root_rsa', 'inter_a', 'leaf_eku_both', '', 8, 'server', '', '', 'best', 0)
    add('eku_client_only_server_purpose', 'root_rsa', 'inter_a', 'leaf_eku_client', '', 8, 'server', '', '',
        'best', 5)
    add('eku_client_only_client_purpose', 'root_rsa', 'inter_a', 'leaf_eku_client', '', 8, 'client', '', '',
        'best', 0)
    add('eku_any', 'root_rsa', 'inter_a', 'leaf_eku_any', '', 8, 'server', '', '', 'best', 0)
    add('issuer_eku_client_purpose', 'root_rsa', 'inter_eku_server', 'leaf_eku_ca', '', 8, 'client', '', '',
        'best', 5)
    add('self_signed_anchor', 'leaf_selfsigned', '', 'leaf_selfsigned', '', 8, 'any', '', '', 'best', 0)
    add('pss_chain', 'root_pss', '', 'leaf_pss_signed', '', 8, 'any', '', '', 'best', 0)
    add('ec_chain', 'root_ec', '', 'leaf_ec', '', 8, 'any', '', '', 'best', 0)
    add('ed25519_chain', 'root_ed25519', '', 'leaf_ed25519', '', 8, 'any', '', '', 'best', 0)
    add('expired_root', 'root_expired', '', 'leaf_expired_root', '', 8, 'any', '', '', 'best', 1)
    return rows


def build_crl(issuer_cert, issuer_key, revoked, *, this_update=PAST, next_update=FUTURE,
              extensions=(), crl_number=None, algorithm=hashes.SHA256(), key=None):
    builder = x509.CertificateRevocationListBuilder()
    builder = builder.issuer_name(issuer_cert.subject)
    builder = builder.last_update(this_update)
    builder = builder.next_update(next_update)
    for serial in revoked:
        entry = x509.RevokedCertificateBuilder().serial_number(serial).revocation_date(this_update).build()
        builder = builder.add_revoked_certificate(entry)
    for extension, critical in extensions:
        builder = builder.add_extension(extension, critical=critical)
    return builder.sign(key if key is not None else issuer_key, algorithm)


def crl_fixtures(keys):
    rows = []
    leaf_ok_cert = x509.load_der_x509_certificate((CERTS / 'leaf_ok.der').read_bytes())
    inter = x509.load_der_x509_certificate((CERTS / 'inter_a.der').read_bytes())
    inter_key = keys['inter_key']
    root = keys['root']
    root_key = keys['root_key']
    # CRL from the intermediate revoking the leaf.
    revoking = build_crl(inter, inter_key, [leaf_ok_cert.serial_number])
    save(CRLS, 'crl_leaf_revoked', revoking.public_bytes(serialization.Encoding.DER))
    rows.append('crl_leaf_revoked|inter_a|' + f'{leaf_ok_cert.serial_number:x}|0|0|1|1')
    clean = build_crl(inter, inter_key, [])
    save(CRLS, 'crl_leaf_clean', clean.public_bytes(serialization.Encoding.DER))
    rows.append('crl_leaf_clean|inter_a||0|0|1|1')
    expired = build_crl(inter, inter_key, [leaf_ok_cert.serial_number], next_update=EXPIRED)
    save(CRLS, 'crl_expired', expired.public_bytes(serialization.Encoding.DER))
    rows.append('crl_expired|inter_a|' + f'{leaf_ok_cert.serial_number:x}|0|0|0|1')
    future = build_crl(inter, inter_key, [], this_update=FUTURE_START, next_update=FUTURE)
    save(CRLS, 'crl_not_yet_valid', future.public_bytes(serialization.Encoding.DER))
    rows.append('crl_not_yet_valid|inter_a||0|0|0|1')
    wrong_key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    bad_signature = build_crl(inter, wrong_key, [leaf_ok_cert.serial_number])
    save(CRLS, 'crl_bad_signature', bad_signature.public_bytes(serialization.Encoding.DER))
    rows.append('crl_bad_signature|inter_a|' + f'{leaf_ok_cert.serial_number:x}|0|0|1|0')
    other_issuer = build_crl(root, root_key, [leaf_ok_cert.serial_number])
    save(CRLS, 'crl_other_issuer', other_issuer.public_bytes(serialization.Encoding.DER))
    rows.append('crl_other_issuer|root_rsa|' + f'{leaf_ok_cert.serial_number:x}|0|0|1|1')
    # Unsupported IDP critical extension (2.5.29.28) with an empty scope.
    idp = x509.UnrecognizedExtension(x509.ObjectIdentifier('2.5.29.28'), b'\x30\x00')
    idp_crl = build_crl(inter, inter_key, [leaf_ok_cert.serial_number], extensions=[(idp, True)])
    save(CRLS, 'crl_idp_critical', idp_crl.public_bytes(serialization.Encoding.DER))
    rows.append('crl_idp_critical|inter_a|' + f'{leaf_ok_cert.serial_number:x}|0|0|1|1')
    unknown_extension = x509.UnrecognizedExtension(x509.ObjectIdentifier('1.3.6.1.4.1.99999.2'), b'\x05\x00')
    unknown_crl = build_crl(inter, inter_key, [leaf_ok_cert.serial_number],
                             extensions=[(unknown_extension, True)])
    save(CRLS, 'crl_unknown_critical', unknown_crl.public_bytes(serialization.Encoding.DER))
    rows.append('crl_unknown_critical|inter_a|' + f'{leaf_ok_cert.serial_number:x}|1|0|1|1')
    # Delta CRL indicator (2.5.29.27) critical with no base CRL.
    delta_value = b'\x02\x01\x05'
    delta = x509.UnrecognizedExtension(x509.ObjectIdentifier('2.5.29.27'), delta_value)
    delta_crl = build_crl(inter, inter_key, [leaf_ok_cert.serial_number], extensions=[(delta, True)])
    save(CRLS, 'crl_delta_indicator', delta_crl.public_bytes(serialization.Encoding.DER))
    rows.append('crl_delta_indicator|inter_a|' + f'{leaf_ok_cert.serial_number:x}|0|1|1|1')
    # ECDSA issued CRL from the EC root revoking itself is meaningless; keep signature coverage.
    ec_inter_key = ec.generate_private_key(ec.SECP256R1())
    ec_crl = build_crl(root, ec_inter_key, [], algorithm=hashes.SHA256())
    save(CRLS, 'crl_wrong_issuer_key', ec_crl.public_bytes(serialization.Encoding.DER))
    rows.append('crl_wrong_issuer_key|root_rsa||0|0|1|0')
    (BASE / 'crl' / 'crls.tsv').write_text(
        '# file|issuer|revoked|unknown_critical|delta|time_valid|signature_valid\n'
        + '\n'.join(rows) + '\n', encoding='ascii')
    return rows


def ocsp_fixtures(keys):
    rows = []
    leaf_ok_cert = x509.load_der_x509_certificate((CERTS / 'leaf_ok.der').read_bytes())
    inter = x509.load_der_x509_certificate((CERTS / 'inter_a.der').read_bytes())
    inter_key = keys['inter_key']
    revoked_time = datetime.datetime(2022, 1, 1, tzinfo=datetime.timezone.utc)
    def build(certificate, issuer, issuer_key, status, *, hash_algorithm=hashes.SHA256(),
              this_update=PAST, next_update=FUTURE, responder_key=None, responder_cert=None,
              encoding=None, response_status=None):
        if response_status is not None:
            return ocsp.OCSPResponseBuilder.build_unsuccessful(response_status)
        builder = ocsp.OCSPResponseBuilder()
        builder = builder.add_response(certificate, issuer, hash_algorithm,
                                       status, this_update, next_update,
                                       revoked_time if status == ocsp.OCSPCertStatus.REVOKED else None,
                                       x509.ReasonFlags.key_compromise
                                       if status == ocsp.OCSPCertStatus.REVOKED else None)
        if responder_cert is not None:
            builder = builder.certificates([responder_cert])
            builder = builder.responder_id(encoding, responder_cert)
        else:
            builder = builder.responder_id(ocsp.OCSPResponderEncoding.NAME, issuer)
        return builder.sign(responder_key if responder_key is not None else issuer_key,
                            hashes.SHA256())
    good = build(leaf_ok_cert, inter, inter_key, ocsp.OCSPCertStatus.GOOD)
    save(OCSPS, 'ocsp_good_sha256', good.public_bytes(serialization.Encoding.DER))
    revoked = build(leaf_ok_cert, inter, inter_key, ocsp.OCSPCertStatus.REVOKED)
    save(OCSPS, 'ocsp_revoked_sha256', revoked.public_bytes(serialization.Encoding.DER))
    unknown = build(leaf_ok_cert, inter, inter_key, ocsp.OCSPCertStatus.UNKNOWN)
    save(OCSPS, 'ocsp_unknown_sha256', unknown.public_bytes(serialization.Encoding.DER))
    good_sha1 = build(leaf_ok_cert, inter, inter_key, ocsp.OCSPCertStatus.GOOD, hash_algorithm=hashes.SHA1())
    save(OCSPS, 'ocsp_good_sha1', good_sha1.public_bytes(serialization.Encoding.DER))
    expired = build(leaf_ok_cert, inter, inter_key, ocsp.OCSPCertStatus.GOOD, next_update=EXPIRED)
    save(OCSPS, 'ocsp_expired', expired.public_bytes(serialization.Encoding.DER))
    # Delegated responder certificate with OCSPSigning EKU.
    responder_key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    responder_cert = make_cert(name('NeForce OCSP Responder'), inter.subject, responder_key.public_key(),
                               inter_key, ca=False,
                               eku=[ExtendedKeyUsageOID.OCSP_SIGNING])
    save(CERTS, 'ocsp_responder', responder_cert.public_bytes(serialization.Encoding.DER))
    delegated_name = build(leaf_ok_cert, inter, inter_key, ocsp.OCSPCertStatus.GOOD,
                           responder_key=responder_key, responder_cert=responder_cert,
                           encoding=ocsp.OCSPResponderEncoding.NAME)
    save(OCSPS, 'ocsp_delegated_name', delegated_name.public_bytes(serialization.Encoding.DER))
    delegated_key = build(leaf_ok_cert, inter, inter_key, ocsp.OCSPCertStatus.GOOD,
                          responder_key=responder_key, responder_cert=responder_cert,
                          encoding=ocsp.OCSPResponderEncoding.HASH)
    save(OCSPS, 'ocsp_delegated_key', delegated_key.public_bytes(serialization.Encoding.DER))
    corrupt = bytearray(good.public_bytes(serialization.Encoding.DER))
    corrupt[-1] ^= 0x01
    save(OCSPS, 'ocsp_foreign_signer', bytes(corrupt))
    unsuccessful = build(leaf_ok_cert, inter, inter_key, ocsp.OCSPCertStatus.GOOD,
                         response_status=ocsp.OCSPResponseStatus.TRY_LATER)
    save(OCSPS, 'ocsp_try_later', unsuccessful.public_bytes(serialization.Encoding.DER))
    # Table for direct ocsp_response API checks.
    rows.append('ocsp_good_sha256|1|0|0|1|0')
    rows.append('ocsp_revoked_sha256|1|2|1|1|0')
    rows.append('ocsp_unknown_sha256|1|3|0|1|0')
    rows.append('ocsp_good_sha1|1|0|0|1|0')
    rows.append('ocsp_expired|1|0|0|1|0')
    rows.append('ocsp_delegated_name|1|0|0|1|0')
    rows.append('ocsp_delegated_key|1|0|0|1|0')
    rows.append('ocsp_foreign_signer|1|0|0|1|1')
    rows.append('ocsp_try_later|0|0|0|0|0')
    (BASE / 'ocsp' / 'responses.tsv').write_text(
        '# file|successful|status(0 good,1 revoked,2 unknown,3 other)|has_revocation_time|find_ok|bad_signature\n'
        + '\n'.join(rows) + '\n', encoding='ascii')
    return rows


def store_cases():
    rows = []
    def add(case, root, inter_name, leaf_name, hostname, max_depth, purpose, crls, ocsps, mode, error):
        rows.append('|'.join([case, root, inter_name, leaf_name, hostname, str(max_depth), purpose,
                              crls, ocsps, mode, str(error)]))
    add('crl_revoked', 'root_rsa', 'inter_a', 'leaf_ok', '', 8, 'any', 'crl_leaf_revoked', '', 'best', 8)
    add('crl_clean', 'root_rsa', 'inter_a', 'leaf_ok', '', 8, 'any', 'crl_leaf_clean', '', 'best', 0)
    add('crl_other_issuer_ignored', 'root_rsa', 'inter_a', 'leaf_ok', '', 8, 'any', 'crl_other_issuer', '',
        'best', 0)
    add('crl_expired_best_effort', 'root_rsa', 'inter_a', 'leaf_ok', '', 8, 'any', 'crl_expired', '', 'best', 0)
    add('crl_expired_strict', 'root_rsa', 'inter_a', 'leaf_ok', '', 8, 'any', 'crl_expired', '', 'strict', 1)
    add('crl_not_yet_valid_strict', 'root_rsa', 'inter_a', 'leaf_ok', '', 8, 'any', 'crl_not_yet_valid', '',
        'strict', 1)
    add('crl_bad_signature_strict', 'root_rsa', 'inter_a', 'leaf_ok', '', 8, 'any', 'crl_bad_signature', '',
        'strict', 4)
    add('crl_bad_signature_best_effort', 'root_rsa', 'inter_a', 'leaf_ok', '', 8, 'any', 'crl_bad_signature', '',
        'best', 0)
    add('crl_idp_supported_revoked', 'root_rsa', 'inter_a', 'leaf_ok', '', 8, 'any', 'crl_idp_critical', '',
        'strict', 8)
    add('crl_unknown_critical_strict', 'root_rsa', 'inter_a', 'leaf_ok', '', 8, 'any', 'crl_unknown_critical',
        '', 'strict', 5)
    add('crl_delta_strict', 'root_rsa', 'inter_a', 'leaf_ok', '', 8, 'any', 'crl_delta_indicator', '', 'strict',
        5)
    add('ocsp_good', 'root_rsa', 'inter_a', 'leaf_ok', '', 8, 'any', '', 'ocsp_good_sha256', 'best', 0)
    add('ocsp_revoked', 'root_rsa', 'inter_a', 'leaf_ok', '', 8, 'any', '', 'ocsp_revoked_sha256', 'best', 8)
    add('ocsp_unknown_strict', 'root_rsa', 'inter_a', 'leaf_ok', '', 8, 'any', '', 'ocsp_unknown_sha256',
        'strict', 5)
    add('ocsp_unknown_best_effort', 'root_rsa', 'inter_a', 'leaf_ok', '', 8, 'any', '', 'ocsp_unknown_sha256',
        'best', 0)
    add('ocsp_expired_strict', 'root_rsa', 'inter_a', 'leaf_ok', '', 8, 'any', '', 'ocsp_expired', 'strict', 1)
    add('ocsp_foreign_strict', 'root_rsa', 'inter_a', 'leaf_ok', '', 8, 'any', '', 'ocsp_foreign_signer',
        'strict', 4)
    add('ocsp_delegated_name', 'root_rsa', 'inter_a', 'leaf_ok', '', 8, 'any', '', 'ocsp_delegated_name',
        'best', 0)
    add('ocsp_delegated_key', 'root_rsa', 'inter_a', 'leaf_ok', '', 8, 'any', '', 'ocsp_delegated_key',
        'best', 0)
    add('ocsp_against_crl', 'root_rsa', 'inter_a', 'leaf_ok', '', 8, 'any', 'crl_leaf_revoked',
        'ocsp_good_sha256', 'best', 8)
    return rows


def main():
    keys = build()
    crl_fixtures(keys)
    ocsp_fixtures(keys)
    cert_rows(keys)
    (BASE / 'mutations.tsv').write_text(
        '# base|der|expect_parse\n' + '\n'.join(mutation_rows()) + '\n', encoding='ascii')
    (BASE / 'chains.tsv').write_text(
        '# case|root|inter|leaf|hostname|max_depth|purpose|crls|ocsps|mode|error\n'
        + '\n'.join(chain_rows()) + '\n', encoding='ascii')
    (BASE / 'store_cases.tsv').write_text(
        '# case|root|inter|leaf|hostname|max_depth|purpose|crls|ocsps|mode|error\n'
        + '\n'.join(store_cases()) + '\n', encoding='ascii')
    print('x509 fixtures:', len(list(CERTS.glob('*.der'))), 'certs,', len(list(CRLS.glob('*.der'))),
          'crls,', len(list(OCSPS.glob('*.der'))), 'ocsp responses')


if __name__ == '__main__':
    main()