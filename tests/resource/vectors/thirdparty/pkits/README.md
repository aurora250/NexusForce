# NIST PKITS 1.0.1 vectors

- Test-data source: <https://csrc.nist.gov/projects/pki-testing>
  (`PKITS_data.zip`, SHA-256
  `592f66030d2eff80fced7ad022e197d96b7ee4ccce7da9df9c9b2007b1665665`)
- Expected-results source: Go 1.25.0 `src/crypto/x509/testdata/nist-pkits/vectors.json`
  (SHA-256 `a1a62b4d429c9630d298cbdcb65aee3b6e734fa2a858ca0ca32fd4134bb99c28`),
  extracted from the PKITS PDF.
- License: public domain (United States Government Work, 17 U.S.C. 105);
  see `ReadMe.txt` and `README.md` from NIST/Go.
- Imported: 2027-01-02

`certs/` and `crls/` are from `PKITS_data.zip`; `vectors.json` is the Go
expected-result list. The runner uses a fixed validation time
`2027-01-01T00:00:00Z` and a fixed 256-depth limit (the PKITS chains are much
shorter). Revocation sections 4.4, 4.5, 4.14 and 4.15 use
`x509_revocation_mode::require` (a valid, applicable CRL/OCSP non-revocation
proof is required for the target leaf; trust anchors are exempt and
intermediates use strict); all other sections use `strict`.

Imported sections: 4.1 (non-DSA), 4.2, 4.3, 4.4, 4.5, 4.13, 4.14, 4.15 and
4.16, for 136 cases. Excluded cases are listed in `excluded_cases.tsv`: 110 cases from `4.6`-`4.12`
certificate-policy processing (the library has no policy processing) and 3
cases from `4.1.4`-`4.1.6` DSA (not implemented). No other PKITS case is
silently skipped. A certificate or CRL parse failure is treated as a
validation rejection; an expected-valid parse failure remains a test failure.
