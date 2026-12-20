#pragma once
#include "S3Client.h"

#include <functional>

// Environment overrides for the S3 settings, so that keys never have to be in
// a file in the repository (CI passes them from secrets):
//
//   XKLWS_S3_ENDPOINT  XKLWS_S3_REGION  XKLWS_S3_BUCKET
//   XKLWS_S3_ACCESS_KEY  XKLWS_S3_SECRET_KEY
//
// A variable that is set and not empty replaces the value in `base`. An unset
// or empty one leaves it alone: a CI secret that is not available (a pull
// request from a fork) arrives as an empty string and must not blank a value.
using S3EnvLookup = std::function<const char *(const char *name)>;

S3Client::Config s3ConfigFromEnvironment(S3Client::Config base, const S3EnvLookup &lookup);

// The same, reading the process environment.
S3Client::Config s3ConfigFromEnvironment(S3Client::Config base);
