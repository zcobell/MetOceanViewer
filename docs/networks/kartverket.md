# Kartverket (Norway)

Tide gauges of the Norwegian Mapping Authority, Hydrographic Service. The token is `kartverket`. What
follows was checked against the API's documentation (the PDF linked from
<https://vannstand.kartverket.no/>, revision of June 2025) and the service itself on 2 January 2027.

- **Service.** `https://vannstand.kartverket.no/tideapi.php`, XML only. The documentation asks for at most
  20 requests a second; the program sends two at once at most, 200 ms apart (`io::wire::origin`).
- **Licence.** CC BY 4.0. Credit: "Norwegian Mapping Authority, Hydrographic Service (Kartverket)".
- **Id.** Three capital letters (`OSL`). One type: `kartverket.tide_gauge`.

**Catalog.** `tide_request=stationlist&type=perm` lists 33 permanent gauges. The documentation calls the
elements `<station>`, and the service sends `<location>`; both are read. Then one request for each gauge,
`tide_request=stationlevels&stationcode=OSL&refcode=cd&lang=en` (a list of codes is refused), gives the
heights of its levels above chart datum. Used are LAT, MSL (1996-2014), MLW, MHW, HAT and NN2000.
Ny-Ålesund has no NN2000. A gauge whose levels cannot be fetched keeps those of the catalog in use.

The first day of a gauge's record is not in the list. `tide_request=obstime` gives it, for one gauge a
request, and its last day is wrong by the documentation's own word. So the catalog does not say since when
a gauge measures, and 33 requests are saved.

**Values.** `tide_request=stationdata&stationcode=OSL&refcode=cd&fromtime=2026-12-01T00:00&totime=2026-12-01T23:59&datatype=obs&interval=10&tzone=0&lang=en`

- Two series: `obs`, the observed level, and `pre`, the predicted tide, of the future too.
  `datatype=all` brings both with one request, and a weather forecast, which is not read.
- One value every 10 minutes, in centimeters above chart datum. Times are UTC with `tzone=0`. `totime` is
  inclusive.
- A range of more than 366 days is cut without a word, so the program asks for at most 365 days at a time.
- A range without one of the service's times in it is an error there. So every window begins and ends at a whole
  10 minutes, which may be beyond the range that was asked for; what lies outside is cut off afterwards.
- A value's `flag` is `obs` or `pre`; one with any other flag is a gap.
- `locationdata` is not used: it is a model of a place, and differed from the gauge by 0.4 cm at Bergen.

**Datums.** Values are fetched on chart datum and shifted by the program, with the heights of
`stationlevels`. The service shifts values too (`refcode=nn2000`), by an offset that differs from the
height that it publishes: 74.3 cm at Oslo, where `stationlevels` says 74.7. Over the gauges the difference is
0.4 to 0.7 cm. The published height is used, so that every datum of a gauge comes from one table.

**Errors** come with HTTP 200: `<error>` as the root element or inside it, in words and without a code. A
`<location>` without `<data>` is an answer without values. An answer for another gauge than the one asked for is an
error, and so is a level of the list above whose height cannot be read. A station list of more than 1,000 gauges
is refused, since each of them costs a request.

The recorded answers are in `tests/fixtures/io/kartverket/`.
