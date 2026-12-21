library(tidyverse)

# Pfad und Quelle
pfad <- "zusatzversicherungen"
url_thatday <- str_c(
  "https://thatday.ch/data/",
  "spitalzusatzversicherung-praemien-2026.csv"
)

# Stufen und KPT-Referenzprodukt je Stufe
stufen <- tribble(
  ~tier,               ~stufe,            ~kpt_referenz,
  "general",           "allgemein",       "Spital Allgemein",
  "flex",              "flexibel",        "Spital Flex Top",
  "semi-private",      "halbprivat",      "Spital Halbprivat",
  "private",           "privat",          "Spital Privat",
  "private-worldwide", "privat weltweit", "Spital Privat Welt"
)

# Produktnamen der Quelle auf Namen in produkte.csv abbilden
namen <- tribble(
  ~insurer, ~product,
  ~produkt,
  "KPT", "Spitalzusatz H - Abteilung Allgemein",
  "Spital Allgemein",
  "KPT", "Spitalzusatz H - Abteilung Halbprivat",
  "Spital Halbprivat",
  "KPT", "Spitalzusatz H - Abteilung Privat Schweiz",
  "Spital Privat",
  "KPT", "Spitalzusatz H - Abteilung Privat Welt",
  "Spital Privat Welt",
  "KPT", "Flex Spitalzusatz - Eco",
  "Spital Flex Eco",
  "KPT", "Flex Spitalzusatz - Top",
  "Spital Flex Top",
  "SWICA", "HOSPITA ALLGEMEIN",
  "Hospita Allgemein",
  "SWICA", "HOSPITA HALBPRIVAT",
  "Hospita Halbprivat",
  "SWICA", "HOSPITA PRIVAT",
  "Hospita Privat",
  "SWICA", "HOSPITA PRIVAT WELTWEIT",
  "Hospita Privat Weltweit (BestMed)",
  "SWICA", "HOSPITA FLEX HALBPRIVAT",
  "Hospita Flex Halbprivat",
  "SWICA", "HOSPITA FLEX PRIVAT",
  "Hospita Flex Privat",
  "Concordia", "Spitalversicherung ALLGEMEIN (PE3)",
  "Spitalversicherung ALLGEMEIN",
  "Concordia", "Spitalversicherung HALBPRIVAT (PE2)",
  "Spitalversicherung HALBPRIVAT",
  "Concordia", "Spitalversicherung PRIVAT (PE1)",
  "Spitalversicherung PRIVAT",
  "Concordia", "Spitalversicherung LIBERO (PE4)",
  "Spitalversicherung LIBERO",
  "Visana", "Hospital Flex 48",
  "Spital Flex"
)

# Rohdaten ThatDay (Erhebung August 2026)
thatday_roh <- read_csv(
  url_thatday,
  col_types = cols(monthly_chf = col_double(), .default = col_character())
)

if (nrow(thatday_roh) == 0) {
  stop("Keine Daten von ThatDay erhalten")
}

praemien_2026 <- thatday_roh |>
  left_join(namen, by = c("insurer", "product")) |>
  left_join(stufen, by = "tier") |>
  mutate(
    variante = str_extract(notes, "(?<=variant=)\\w+"),
    produkt = case_when(
      insurer == "CSS" ~ str_c("Spitalversicherung myFlex ", variante),
      !is.na(produkt) ~ produkt,
      .default = product
    ),
    verfuegbar = case_match(
      available,
      "yes" ~ "ja",
      "declined" ~ "abgelehnt",
      "not-offered" ~ "nicht angeboten"
    ),
    geschlecht = case_match(sex, "female" ~ "Frau", "male" ~ "Mann"),
    alter = as.integer(age),
    erhebung = "2026-08",
    quelle = url_thatday
  ) |>
  select(
    kasse = insurer, produkt, produkt_quelle = product, stufe,
    kpt_referenz, kanton = canton, plz = postcode, geschlecht, alter,
    praemie_monat_chf = monthly_chf, verfuegbar, bemerkung = notes,
    erhebung, quelle
  ) |>
  arrange(kasse, stufe, produkt, kanton, geschlecht, alter)

if (any(praemien_2026$praemie_monat_chf < 0, na.rm = TRUE)) {
  stop("Negative Prämien in den ThatDay-Daten")
}

# Breite Übersicht: Frau und Mann je Alter nebeneinander
praemien_2026 |>
  filter(verfuegbar == "ja") |>
  mutate(spalte = str_c(str_to_lower(geschlecht), "_", alter)) |>
  arrange(geschlecht, alter) |>
  pivot_wider(
    id_cols = c(kasse, produkt, stufe, kpt_referenz, kanton, plz),
    names_from = spalte,
    values_from = praemie_monat_chf
  ) |>
  arrange(stufe, kasse, produkt, kanton) |>
  write_csv(file.path(pfad, "praemien_spital_2026_frau_mann.csv"), na = "")
