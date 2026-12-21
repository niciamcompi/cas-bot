library(tidyverse)

# Pfade und Quellen
pfad <- "zusatzversicherungen"
url_thatday <- str_c(
  "https://thatday.ch/data/",
  "spitalzusatzversicherung-praemien-2026.csv"
)
url_guide <- "https://www.insurance-guide.ch/de/spitalzusatzversicherung"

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

write_csv(
  praemien_2026,
  file.path(pfad, "praemien_spital_2026.csv"),
  na = ""
)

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

# Tabelle insurance-guide.ch: Tarif 2027, Mann, PLZ 8001, abgefragt 08.12.2026
praemien_2027 <- tribble(
  ~kasse, ~produkt, ~stufe, ~a30, ~a45, ~a60,
  "SWICA", "Hospita Halbprivat", "halbprivat", 108.60, 138.00, 312.60,
  "SWICA", "Hospita Privat", "privat", 198.60, 252.40, 571.70,
  "Sanitas", "Hospital Extra Liberty", "halbprivat", 56.95, 80.95, 179.95,
  "Sanitas", "Hospital Top Liberty", "privat", 76.40, 118.40, 286.80,
  "Visana", "Spital Halbprivat", "halbprivat", 98.15, 99.55, 197.95,
  "Visana", "Spital Privat Europa", "privat", 149.35, 180.70, 414.80,
  "KPT", "Spital Halbprivat", "halbprivat", 64.70, 124.30, 219.50,
  "KPT", "Spital Privat", "privat", 76.10, 165.50, 293.00
) |>
  pivot_longer(
    starts_with("a"),
    names_to = "alter",
    names_prefix = "a",
    names_transform = as.integer,
    values_to = "praemie_monat_chf"
  ) |>
  mutate(
    kanton = "ZH",
    plz = "8001",
    geschlecht = "Mann",
    bemerkung = if_else(
      produkt == "Hospital Top Liberty",
      "nach variablem Rabatt",
      ""
    ),
    tarifjahr = 2027L,
    abfrage = "2026-12-08",
    quelle = url_guide
  )

write_csv(praemien_2027, file.path(pfad, "praemien_spital_2027.csv"))

# KPT-Vergleich: gleiche Stufe, PLZ, Geschlecht und Alter (KPT = 100)
kpt_2026 <- praemien_2026 |>
  filter(kasse == "KPT", verfuegbar == "ja", produkt == kpt_referenz) |>
  select(kpt_referenz, plz, geschlecht, alter, praemie_kpt = praemie_monat_chf)

vergleich_kpt <- praemien_2026 |>
  filter(kasse != "KPT", verfuegbar == "ja") |>
  inner_join(kpt_2026, by = c("kpt_referenz", "plz", "geschlecht", "alter")) |>
  mutate(
    differenz_chf = round(praemie_monat_chf - praemie_kpt, 2),
    index_kpt = round(praemie_monat_chf / praemie_kpt * 100, 1)
  ) |>
  select(
    kasse, produkt, stufe, kpt_referenz, kanton, plz, geschlecht, alter,
    praemie_monat_chf, praemie_kpt, differenz_chf, index_kpt
  )

write_csv(vergleich_kpt, file.path(pfad, "vergleich_kpt_spital_2026.csv"))

# Übersichten
praemien_2026 |>
  filter(verfuegbar == "ja") |>
  summarise(
    median_chf = median(praemie_monat_chf),
    .by = c(stufe, kasse, geschlecht, alter)
  ) |>
  pivot_wider(
    names_from = c(geschlecht, alter),
    values_from = median_chf,
    names_sort = TRUE
  ) |>
  arrange(stufe, kasse) |>
  print(n = Inf)

vergleich_kpt |>
  summarise(
    n = n(),
    median_index_kpt = median(index_kpt),
    anteil_guenstiger = mean(index_kpt < 100),
    .by = c(stufe, kasse, geschlecht)
  ) |>
  arrange(stufe, geschlecht, median_index_kpt) |>
  print(n = Inf)

praemien_2027 |>
  select(kasse, produkt, alter, praemie_monat_chf) |>
  pivot_wider(names_from = alter, values_from = praemie_monat_chf) |>
  print()
