library(tidyverse)

# Quelle: BAG, Prämiendaten OKP 2027 (opendata.swiss, Datensatz
# "health-insurance-premiums"), Dateien auf opendata.bagnet.ch
pfad <- "zusatzversicherungen"
url_basis <- "https://opendata.bagnet.ch/?r=/download&path="
options(HTTPUserAgent = "Mozilla/5.0 (data-research)", timeout = 600)

# Kassengruppen mit BAG-Nummern der OKP-Versicherer
kassen <- tribble(
  ~versicherer_nr, ~kasse, ~versicherer,
  8, "CSS", "CSS Kranken-Versicherung AG",
  1562, "Helsana", "Helsana Versicherungen AG",
  1384, "SWICA", "SWICA Krankenversicherung AG",
  343, "Groupe Mutuel", "Avenir Assurance Maladie SA",
  1479, "Groupe Mutuel", "Mutuel Assurance Maladie SA",
  1535, "Groupe Mutuel", "Philos Assurance Maladie SA",
  1555, "Visana", "Visana",
  1568, "Visana", "sana24",
  1509, "Sanitas", "Sanitas Grundversicherungen AG",
  290, "Concordia", "CONCORDIA Schweiz. Kranken- und Unfallversicherung AG",
  376, "KPT", "KPT Krankenkasse AG"
)

# Downloads: Prämien und Tarifnamen 2027
dateien <- c(
  praemien = "L1ByYWVtaWVuL1Byw6RtaWVuX0NILmNzdg%3D%3D",
  tarife = "L1ByYWVtaWVuL1RhcmlmZS5jc3Y%3D"
) |>
  imap_chr(\(pfad_bag, name) {
    datei <- tempfile(name, fileext = ".csv")
    download.file(str_c(url_basis, pfad_bag), datei, mode = "wb")
    datei
  })

# Modellnamen aus der Tarifdatei
tarife <- read_csv(dateien["tarife"], col_types = cols(.default = "c")) |>
  filter(Kategorie == "MOD") |>
  transmute(
    versicherer_nr = as.numeric(Versicherer),
    jahr = as.integer(Geschäftsjahr),
    tarif = Tarif,
    modell = Name_DE
  ) |>
  distinct(versicherer_nr, jahr, tarif, .keep_all = TRUE)

# Prämien: nur Standard-Altersuntergruppen (K1, J1, E1)
okp <- read_csv(dateien["praemien"], col_types = cols(.default = "c")) |>
  transmute(
    versicherer_nr = as.numeric(Versicherer),
    jahr = as.integer(Geschäftsjahr),
    kanton = Kanton,
    praemienregion = as.integer(str_extract(Region, "\\d+$")),
    altersuntergruppe = Altersuntergruppe,
    unfall = if_else(Unfalleinschluss == "MIT_UNF", "mit", "ohne"),
    tarif = Tarif,
    tariftyp = Tariftyp,
    franchise_chf = as.integer(str_extract(Franchise, "\\d+$")),
    ordentliche_franchise = isBaseF == "1",
    praemie_monat_chf = as.numeric(Prämie),
    tarifbezeichnung = Tarifbezeichnung
  ) |>
  filter(altersuntergruppe %in% c("K1", "J1", "E1")) |>
  inner_join(kassen, by = "versicherer_nr") |>
  left_join(tarife, by = c("versicherer_nr", "jahr", "tarif")) |>
  mutate(
    altersklasse = case_match(
      altersuntergruppe,
      "K1" ~ "Kinder 0-18",
      "J1" ~ "Junge Erwachsene 19-25",
      "E1" ~ "Erwachsene 26+"
    ),
    modell = coalesce(modell, tarifbezeichnung),
    modelltyp = case_match(
      tariftyp,
      "BASE" ~ "Standard",
      "PRAXIS" ~ "Hausarzt/HMO",
      "TEL_DIG" ~ "Telmed/digital",
      "FLEX" ~ "Kombiniert/flexibel",
      "PHARM" ~ "Apotheke"
    )
  )

if (nrow(okp) == 0) {
  stop("Keine OKP-Prämien für die gewählten Kassen gefunden.")
}

# Referenz: günstigstes KPT-Modell desselben Typs in derselben Zelle
schluessel <- c(
  "jahr", "kanton", "praemienregion", "altersklasse", "unfall",
  "tariftyp", "franchise_chf"
)

referenz_kpt <- okp |>
  filter(kasse == "KPT") |>
  slice_min(
    praemie_monat_chf,
    n = 1,
    with_ties = FALSE,
    by = all_of(schluessel)
  ) |>
  select(
    all_of(schluessel),
    modell_kpt = modell,
    praemie_kpt_chf = praemie_monat_chf
  )

okp_vergleich <- okp |>
  left_join(referenz_kpt, by = schluessel) |>
  mutate(
    differenz_kpt_chf = round(praemie_monat_chf - praemie_kpt_chf, 2),
    index_kpt = round(praemie_monat_chf / praemie_kpt_chf * 100, 1)
  ) |>
  select(
    jahr, kasse, versicherer_nr, versicherer, kanton, praemienregion,
    altersklasse, unfall, modelltyp, modell, franchise_chf,
    ordentliche_franchise, praemie_monat_chf, modell_kpt, praemie_kpt_chf,
    differenz_kpt_chf, index_kpt
  ) |>
  arrange(
    jahr, kanton, praemienregion, altersklasse, unfall, modelltyp,
    franchise_chf, praemie_monat_chf
  )

write_csv(okp_vergleich, file.path(pfad, "okp_praemien_bag.csv"), na = "")

# Kurzer Überblick: Erwachsene, mit Unfall, Franchise 300, Index zu KPT
okp_vergleich |>
  filter(
    altersklasse == "Erwachsene 26+", unfall == "mit", franchise_chf == 300
  ) |>
  summarise(
    median_praemie_chf = median(praemie_monat_chf),
    median_index_kpt = median(index_kpt, na.rm = TRUE),
    .by = c(jahr, modelltyp, kasse)
  ) |>
  arrange(jahr, modelltyp, median_index_kpt) |>
  print(n = Inf)
